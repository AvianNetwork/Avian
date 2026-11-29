// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2019 The Bitcoin Core developers
// Copyright (c) 2017 The Raven Core developers
// Copyright (c) 2022 The Avian Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <primitives/block.h>

#include <hash.h>
#include <logging.h>
#include <span.h>
#include <streams.h>
#include <sync.h>
#include <tinyformat.h>
#include <util/fs.h>
#include <util/fs_helpers.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wundef"
#pragma GCC diagnostic ignored "-Wredundant-decls"
#include <algo/minotaurx/minotaurx.h>
#include <algo/x16r/x16r.h>
#pragma GCC diagnostic pop

#include <cstdint>
#include <cstring>
#include <unordered_map>


// Global PoW algorithm timestamps, set during initialization
static uint32_t g_nX16rtTimestamp = 0;
static uint32_t g_nDualAlgoTimestamp = 0;
static bool g_bPoWParamsSet = false;

// ========================================================================
// PowCache: global cache mapping SHA256d header hash -> PoW hash
// Avoids recomputing expensive X16R/X16RT/MinotaurX hashes
// ========================================================================
static constexpr size_t DEFAULT_POW_CACHE_SIZE = 10000000;

struct Uint256Hasher {
    size_t operator()(const uint256& v) const {
        // Use first 8 bytes as hash (good distribution for block hashes)
        return ReadLE64(v.data());
    }
};

static RecursiveMutex cs_powcache;
static std::unordered_map<uint256, uint256, Uint256Hasher> g_pow_cache GUARDED_BY(cs_powcache);
static size_t g_pow_cache_max_size = DEFAULT_POW_CACHE_SIZE;

void SetPoWHashParams(uint32_t nX16rtTimestamp, uint32_t nDualAlgoTimestamp)
{
    g_nX16rtTimestamp = nX16rtTimestamp;
    g_nDualAlgoTimestamp = nDualAlgoTimestamp;
    g_bPoWParamsSet = true;
}

bool ArePoWHashParamsSet()
{
    return g_bPoWParamsSet;
}

// ========================================================================
// PowCache disk persistence
// Format: [uint64_t version][uint64_t count][count × (uint256 key + uint256 value)]
//         [uint256 checksum of everything before it]
// A cached value is used as the header's hash, so with a damaged entry a block read
// from disk no longer matches its index entry. Version 1 had no checksum; it is still
// read, since dropping it would mean computing those hashes again.
// ========================================================================
static constexpr uint64_t POWCACHE_FILE_VERSION = 2;
static constexpr uint64_t POWCACHE_FILE_VERSION_NO_CHECKSUM = 1;

size_t PowCacheSize()
{
    LOCK(cs_powcache);
    return g_pow_cache.size();
}

bool SavePowCache(const fs::path& cache_path)
{
    LOCK(cs_powcache);
    if (g_pow_cache.empty()) {
        LogInfo("PowCache: nothing to save (cache empty)\n");
        return true;
    }

    // Write to temporary file, then atomically rename
    const fs::path tmp_path = cache_path + ".new";
    AutoFile file{fsbridge::fopen(tmp_path, "wb")};
    if (file.IsNull()) {
        LogError("PowCache: failed to open %s for writing\n", fs::PathToString(tmp_path));
        return false;
    }

    try {
        uint64_t version = POWCACHE_FILE_VERSION;
        uint64_t count = g_pow_cache.size();
        HashedSourceWriter hasher{file};
        hasher << version;
        hasher << count;

        for (const auto& [headerHash, powHash] : g_pow_cache) {
            hasher << headerHash;
            hasher << powHash;
        }
        file << hasher.GetHash();

        if (!file.Commit()) {
            (void)file.fclose();
            fs::remove(tmp_path);
            LogError("PowCache: failed to flush %s\n", fs::PathToString(tmp_path));
            return false;
        }

        if (file.fclose() != 0) {
            fs::remove(tmp_path);
            LogError("PowCache: failed to close %s\n", fs::PathToString(tmp_path));
            return false;
        }

        if (!RenameOver(tmp_path, cache_path)) {
            fs::remove(tmp_path);
            LogError("PowCache: failed to rename %s to %s\n", fs::PathToString(tmp_path), fs::PathToString(cache_path));
            return false;
        }

        LogInfo("PowCache: saved %llu entries to %s\n", (unsigned long long)count, fs::PathToString(cache_path));
    } catch (const std::exception& e) {
        LogError("PowCache: error saving: %s\n", e.what());
        (void)file.fclose();
        fs::remove(tmp_path);
        return false;
    }
    return true;
}

bool LoadPowCache(const fs::path& cache_path)
{
    if (!fs::exists(cache_path)) {
        LogInfo("PowCache: no cache file found at %s, starting fresh\n", fs::PathToString(cache_path));
        return true;
    }

    AutoFile file{fsbridge::fopen(cache_path, "rb")};
    if (file.IsNull()) {
        LogError("PowCache: failed to open %s for reading\n", fs::PathToString(cache_path));
        return false;
    }

    try {
        HashVerifier verifier{file};
        uint64_t version;
        verifier >> version;
        if (version != POWCACHE_FILE_VERSION && version != POWCACHE_FILE_VERSION_NO_CHECKSUM) {
            LogError("PowCache: unsupported version %llu in %s, ignoring\n", (unsigned long long)version, fs::PathToString(cache_path));
            return true; // Not fatal, just start with empty cache
        }

        uint64_t count;
        verifier >> count;

        // Sanity check: each entry is 64 bytes (two uint256), limit to reasonable size
        if (count > 50000000ULL) {
            LogError("PowCache: file claims %llu entries, ignoring as too large\n", (unsigned long long)count);
            return true;
        }

        LOCK(cs_powcache);
        g_pow_cache.clear();
        g_pow_cache.reserve(count);

        uint256 headerHash, powHash;
        for (uint64_t i = 0; i < count; ++i) {
            verifier >> headerHash;
            verifier >> powHash;
            g_pow_cache[headerHash] = powHash;
        }

        if (version != POWCACHE_FILE_VERSION_NO_CHECKSUM) {
            uint256 checksum;
            file >> checksum;
            if (checksum != verifier.GetHash()) {
                LogError("PowCache: checksum mismatch in %s, the file is damaged. Starting with empty cache.\n", fs::PathToString(cache_path));
                g_pow_cache.clear();
                return true;
            }
        }

        LogInfo("PowCache: loaded %llu entries from %s\n", (unsigned long long)count, fs::PathToString(cache_path));
    } catch (const std::exception& e) {
        LogError("PowCache: error loading: %s. Starting with empty cache.\n", e.what());
        LOCK(cs_powcache);
        g_pow_cache.clear();
        return true; // Not fatal
    }
    return true;
}

uint256 CBlockHeader::GetSHA256Hash() const
{
    return (HashWriter{} << *this).GetHash();
}

uint256 CBlockHeader::ComputePoWHash(uint32_t nX16rtTimestamp, uint32_t nDualAlgoTimestamp) const
{
    // Serialize the header to get the raw 80 bytes
    DataStream ss{};
    ss << *this;
    const unsigned char* pbegin = reinterpret_cast<const unsigned char*>(ss.data());
    const unsigned char* pend = pbegin + ss.size();

    if (nTime > nX16rtTimestamp) {
        if (nTime > nDualAlgoTimestamp) {
            // Multi algo (x16rt + MinotaurX)
            switch (GetPoWType()) {
            case POW_TYPE_X16RT: {
                uint32_t nTimeX16r = nTime & TIME_MASK;
                uint256 hashTime = Hash(std::span{reinterpret_cast<const unsigned char*>(&nTimeX16r), sizeof(nTimeX16r)});
                return HashX16R(pbegin, pend, hashTime);
            }
            case POW_TYPE_MINOTAURX: {
                return Minotaurx(pbegin, pend, true);
            }
            default:
                // Don't crash on invalid blockType, just return a bad hash
                return HIGH_HASH;
            }
        } else {
            // x16rt before dual-algo
            uint32_t nTimeX16r = nTime & TIME_MASK;
            uint256 hashTime = Hash(std::span{reinterpret_cast<const unsigned char*>(&nTimeX16r), sizeof(nTimeX16r)});
            return HashX16R(pbegin, pend, hashTime);
        }
    } else {
        // x16r (uses hashPrevBlock for hash selection)
        return HashX16R(pbegin, pend, hashPrevBlock);
    }
}

uint256 CBlockHeader::GetHash() const
{
    if (!g_bPoWParamsSet) {
        // Before PoW params are initialized (e.g., during genesis block creation),
        // fall back to SHA256d. This is safe because:
        // - Genesis block hashGenesisBlock is set to the known PoW hash constant
        // - No block validation occurs before params are initialized
        return GetSHA256Hash();
    }

    // Per-object cache (lockless fast path). The acquire load pairs with the
    // release store in the publish step below, so if the flag reads true the
    // value write has happened-before and is fully visible.
    if (m_hasPoWHash.load(std::memory_order_acquire)) {
        return m_cachedPoWHash;
    }

    // Global PowCache lookup (keyed by SHA256d header hash)
    const uint256 headerHash = GetSHA256Hash();
    uint256 powHash;
    bool found = false;
    {
        LOCK(cs_powcache);
        auto it = g_pow_cache.find(headerHash);
        if (it != g_pow_cache.end()) {
            powHash = it->second;
            found = true;
        }
    }

    if (!found) {
        // Cache miss: compute the expensive PoW hash (outside any lock).
        powHash = ComputePoWHash(g_nX16rtTimestamp, g_nDualAlgoTimestamp);
        LOCK(cs_powcache);
        if (g_pow_cache.size() >= g_pow_cache_max_size * 2) {
            // Simple eviction: clear when we hit 2x max size
            g_pow_cache.clear();
        }
        g_pow_cache[headerHash] = powHash;
    }

    // Publish to the per-object cache exactly once. Guarding the write under
    // cs_powcache (and by the flag) means only the first thread ever writes
    // m_cachedPoWHash, so the lockless readers above never race with a write.
    {
        LOCK(cs_powcache);
        if (!m_hasPoWHash.load(std::memory_order_relaxed)) {
            m_cachedPoWHash = powHash;
            m_hasPoWHash.store(true, std::memory_order_release);
        }
    }

    return powHash;
}

void CBlockHeader::HashWithoutPowCache() const
{
    // Before the parameters are set GetHash() is the SHA256d hash and caches nothing
    if (!g_bPoWParamsSet) return;
    const uint256 powHash{ComputePoWHash(g_nX16rtTimestamp, g_nDualAlgoTimestamp)};
    LOCK(cs_powcache);
    m_cachedPoWHash = powHash;
    m_hasPoWHash.store(true, std::memory_order_release);
}

uint256 CBlockHeader::GetX16RHash() const
{
    DataStream ss{};
    ss << *this;
    const unsigned char* pbegin = reinterpret_cast<const unsigned char*>(ss.data());
    const unsigned char* pend = pbegin + ss.size();
    return HashX16R(pbegin, pend, hashPrevBlock);
}

// MinotaurX hash of arbitrary data
uint256 CBlockHeader::MinotaurxHashArbitrary(const char* data)
{
    return Minotaurx(data, data + strlen(data), true);
}

std::string CBlock::ToString() const
{
    std::stringstream s;
    s << strprintf("CBlock(hash=%s, ver=0x%08x, hashPrevBlock=%s, hashMerkleRoot=%s, nTime=%u, nBits=%08x, nNonce=%u, vtx=%u)\n",
        GetHash().ToString(),
        nVersion,
        hashPrevBlock.ToString(),
        hashMerkleRoot.ToString(),
        nTime, nBits, nNonce,
        vtx.size());
    for (const auto& tx : vtx) {
        s << "  " << tx->ToString() << "\n";
    }
    return s.str();
}
