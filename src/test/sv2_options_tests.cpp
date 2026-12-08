// Copyright (c) 2026 The Avian Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <chainparamsbase.h>
#include <common/args.h>
#include <fstream>
#include <key.h>
#include <pubkey.h>
#include <netbase.h>
#include <primitives/block.h>
#include <sv2/options.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>
#include <util/fs.h>
#include <util/result.h>
#include <util/time.h>

#include <limits>
#include <set>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(sv2_options_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(default_ports_are_distinct_and_unused)
{
    // Every chain needs its own port, and none may collide with a port the
    // node already uses. There are three such sets per chain and not two: the
    // P2P port, the RPC port, and the Tor onion service target. Leaving that
    // last one out is what let the regtest default collide with 18445 and stop
    // the node listening. Read from the chain parameters, not written out here.
    const std::vector<ChainType> chains{ChainType::MAIN, ChainType::TESTNET, ChainType::TESTNET4,
                                        ChainType::SIGNET, ChainType::REGTEST};
    std::set<uint16_t> taken;
    ArgsManager args;
    for (const ChainType chain : chains) {
        const auto params{CreateChainParams(args, chain)};
        taken.insert(params->GetDefaultPort());
        taken.insert(params->GetDefaultOnionPort());
        taken.insert(CreateBaseChainParams(chain)->RPCPort());
    }
    std::set<uint16_t> seen;
    for (const ChainType chain : chains) {
        const uint16_t port{sv2::DefaultPort(chain)};
        BOOST_CHECK_MESSAGE(taken.count(port) == 0, "sv2 default port collides with an existing port");
        BOOST_CHECK_MESSAGE(seen.insert(port).second, "two chains share an sv2 default port");
    }
    BOOST_CHECK_EQUAL(seen.size(), 5u);
}

BOOST_AUTO_TEST_CASE(defaults_bind_to_loopback)
{
    // The Noise handshake authenticates the server to the client and not the
    // reverse, so a default of anything but loopback would quietly expose an
    // unauthenticated port.
    const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
    BOOST_REQUIRE(opts);
    BOOST_REQUIRE_EQUAL(opts->binds.size(), 1u);
    BOOST_CHECK(opts->binds.front().IsLocal());
    BOOST_CHECK_EQUAL(opts->binds.front().GetPort(), sv2::DefaultPort(ChainType::REGTEST));
    // No allow list means loopback only, rather than everything.
    BOOST_CHECK(opts->allow.empty());
}

BOOST_AUTO_TEST_CASE(bind_and_port_parsing)
{
    m_args.ForceSetArg("-sv2bind", "127.0.0.1:12345");
    {
        const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
        BOOST_REQUIRE(opts);
        BOOST_REQUIRE_EQUAL(opts->binds.size(), 1u);
        BOOST_CHECK_EQUAL(opts->binds.front().ToStringAddrPort(), "127.0.0.1:12345");
    }

    // A bind without a port picks up -sv2port.
    m_args.ForceSetArg("-sv2bind", "127.0.0.1");
    m_args.ForceSetArg("-sv2port", "54321");
    {
        const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
        BOOST_REQUIRE(opts);
        BOOST_CHECK_EQUAL(opts->binds.front().GetPort(), 54321);
    }
}

BOOST_AUTO_TEST_CASE(invalid_values_are_rejected)
{
    // A hostname is refused rather than resolved: a listener should not depend
    // on name resolution, and it is far more likely to be a mistake.
    m_args.ForceSetArg("-sv2bind", "not a host");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    // Reset to a good value rather than to "", which ForceSetArg sets rather
    // than unsets and which ReadOptions then rejects on its own. Every check
    // below expects a failure, so a leftover empty argument would satisfy all
    // of them and prove nothing.
    m_args.ForceSetArg("-sv2bind", "127.0.0.1");

    m_args.ForceSetArg("-sv2allowip", "999.0.0.1/8");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2allowip", "10.0.0.0/8");

    m_args.ForceSetArg("-sv2maxclients", "0");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2maxclients", "16");

    m_args.ForceSetArg("-sv2handshaketimeout", "0");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2handshaketimeout", "10");

    // The send buffer has to hold one whole block, because that is what
    // RequestTransactionData.Success will carry.
    m_args.ForceSetArg("-sv2maxsendbuffer", "4");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2maxsendbuffer", "32");

    // Zero would drop a client on its first refused solution, and a refusal is
    // not always the client's fault.
    m_args.ForceSetArg("-sv2maxrejects", "0");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2maxrejects", "10");

    m_args.ForceSetArg("-sv2certvalidity", "0");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
}

BOOST_AUTO_TEST_CASE(allowip_parsing)
{
    m_args.ForceSetArg("-sv2allowip", "10.0.0.0/8");
    const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
    BOOST_REQUIRE(opts);
    BOOST_REQUIRE_EQUAL(opts->allow.size(), 1u);
    BOOST_CHECK(opts->allow.front().Match(LookupNumeric("10.1.2.3", 0)));
    BOOST_CHECK(!opts->allow.front().Match(LookupNumeric("11.1.2.3", 0)));
}

BOOST_AUTO_TEST_CASE(listening_on_all_interfaces_needs_an_allow_list)
{
    // Naming one interface is itself a restriction, so it needs no allow list.
    // It still admits loopback peers only until one is given, which is
    // Connman::IsAllowed's business rather than this function's.
    m_args.ForceSetArg("-sv2bind", "127.0.0.1:7777");
    BOOST_CHECK(sv2::ReadOptions(m_args, ChainType::REGTEST));

    // A container operator's first instinct. This used to be reported as an
    // invalid address, because CService::IsValid() rejects the unspecified
    // one; now it is accepted, but only alongside an allow list.
    m_args.ForceSetArg("-sv2bind", "0.0.0.0");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));

    // Parsed, but not something to listen on.
    m_args.ForceSetArg("-sv2bind", "255.255.255.255");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));

    // The reason this takes Lookup rather than LookupNumeric: the latter
    // reports failure with a default-constructed CService, which is sixteen
    // zero bytes tagged IPv6 and so passes IsBindAny(). A typo must stay an
    // error and must not become a wildcard bind.
    for (const char* typo : {"256.256.256.256", "localhost", "1.2.3.4:0", ":::", ""}) {
        m_args.ForceSetArg("-sv2bind", typo);
        BOOST_CHECK_MESSAGE(!sv2::ReadOptions(m_args, ChainType::REGTEST),
                            std::string{"-sv2bind accepted '"} + typo + "'");
    }

    m_args.ForceSetArg("-sv2allowip", "172.18.0.0/16");
    m_args.ForceSetArg("-sv2bind", "0.0.0.0");
    {
        const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
        BOOST_REQUIRE(opts);
        BOOST_REQUIRE_EQUAL(opts->binds.size(), 1u);
        BOOST_CHECK(opts->binds.front().IsBindAny());
        BOOST_CHECK_EQUAL(opts->binds.front().GetPort(), sv2::DefaultPort(ChainType::REGTEST));
    }

    m_args.ForceSetArg("-sv2bind", "[::]:7777");
    {
        const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
        BOOST_REQUIRE(opts);
        BOOST_REQUIRE_EQUAL(opts->binds.size(), 1u);
        BOOST_CHECK(opts->binds.front().IsBindAny());
        BOOST_CHECK_EQUAL(opts->binds.front().GetPort(), 7777);
    }
}

BOOST_AUTO_TEST_CASE(key_is_created_then_reused)
{
    const fs::path path{m_args.GetDataDirNet() / "sv2_test_key"};
    BOOST_REQUIRE(!fs::exists(path));

    const auto created{sv2::LoadOrCreateKey(path)};
    BOOST_REQUIRE(created);
    BOOST_CHECK(created->IsValid());
    BOOST_CHECK(fs::exists(path));

    // A restart must reuse the same identity, otherwise every client would
    // have to be reconfigured.
    const auto loaded{sv2::LoadOrCreateKey(path)};
    BOOST_REQUIRE(loaded);
    BOOST_CHECK(created->GetPubKey() == loaded->GetPubKey());
}

BOOST_AUTO_TEST_CASE(corrupt_key_file_is_an_error)
{
    // Silently regenerating here would change the server identity without
    // anyone noticing, so a short or invalid file has to be reported.
    const fs::path path{m_args.GetDataDirNet() / "sv2_short_key"};
    {
        std::ofstream out{path, std::ios::binary};
        out << "too short";
    }
    BOOST_CHECK(!sv2::LoadOrCreateKey(path));
}

BOOST_AUTO_TEST_CASE(certificate_covers_the_static_key)
{
    CKey authority;
    authority.MakeNewKey(/*fCompressedIn=*/true);
    CKey static_key;
    static_key.MakeNewKey(/*fCompressedIn=*/true);

    const int64_t now{GetTime()};
    const auto cert{sv2::MakeCertificate(authority, static_key, now, /*validity_days=*/1)};
    BOOST_REQUIRE(cert);

    const XOnlyPubKey authority_pub{authority.GetPubKey()};
    const XOnlyPubKey static_pub{static_key.GetPubKey()};
    BOOST_CHECK(cert->Verify(static_pub, authority_pub, now) == sv2::CertStatus::OK);
    // Valid for the requested window and no longer. The reason matters here:
    // "expired" is what -sv2certvalidity gets wrong, and it must not be
    // confused with a key problem.
    BOOST_CHECK(cert->Verify(static_pub, authority_pub, now + 23 * 60 * 60) == sv2::CertStatus::OK);
    BOOST_CHECK(cert->Verify(static_pub, authority_pub, now + 25 * 60 * 60) ==
                sv2::CertStatus::EXPIRED);

    // It must not vouch for a different static key.
    CKey other;
    other.MakeNewKey(/*fCompressedIn=*/true);
    BOOST_CHECK(cert->Verify(XOnlyPubKey{other.GetPubKey()}, authority_pub, now) ==
                sv2::CertStatus::BAD_SIGNATURE);
}

BOOST_AUTO_TEST_CASE(the_longest_permitted_validity_does_not_expire_in_the_past)
{
    // not_valid_after is a uint32 of seconds and -sv2certvalidity permits
    // 36500 days, which lands past 2106. Narrowing the sum wrapped it, so the
    // longest window an operator could ask for minted a certificate dated in
    // the 1990s that every client rejected as expired: exactly the failure
    // the ceiling's own comment claimed to prevent.
    CKey authority;
    authority.MakeNewKey(/*fCompressedIn=*/true);
    CKey static_key;
    static_key.MakeNewKey(/*fCompressedIn=*/true);

    const int64_t now{GetTime()};
    const auto cert{sv2::MakeCertificate(authority, static_key, now, /*validity_days=*/36500)};
    BOOST_REQUIRE(cert);
    BOOST_CHECK_EQUAL(cert->not_valid_after, std::numeric_limits<uint32_t>::max());
    BOOST_CHECK(cert->not_valid_after > cert->valid_from);

    const XOnlyPubKey authority_pub{authority.GetPubKey()};
    const XOnlyPubKey static_pub{static_key.GetPubKey()};
    BOOST_CHECK(cert->Verify(static_pub, authority_pub, now) == sv2::CertStatus::OK);
    // 2100-01-01, past any plausible deployment and still inside the field.
    BOOST_CHECK(cert->Verify(static_pub, authority_pub, 4102444800) == sv2::CertStatus::OK);
}

BOOST_AUTO_TEST_CASE(extension_defaults_require_the_avian_extension)
{
    // The default has to be require: the two failure modes it prevents,
    // version rolling and ntime rolling, are both silent. They burn a farm's
    // hashrate and look like bad luck.
    const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
    BOOST_REQUIRE(opts);
    BOOST_CHECK(opts->extension_policy == sv2::ExtensionPolicy::REQUIRE);
    BOOST_CHECK_EQUAL(opts->extension_id, sv2::AVIAN_EXTENSION_ID);

    const std::vector<uint16_t> expected{sv2::AVIAN_EXTENSION_ID};
    BOOST_CHECK(opts->supported_extensions == expected);
    BOOST_CHECK(opts->required_extensions == expected);

    // One algorithm by default, and no version rolling at all.
    const std::vector<POW_TYPE> algos{POW_TYPE_X16RT};
    BOOST_CHECK(opts->pow_algos == algos);
    BOOST_CHECK_EQUAL(opts->version_rolling_mask, 0u);
}

BOOST_AUTO_TEST_CASE(extension_policy_parsing)
{
    m_args.ForceSetArg("-sv2extensionpolicy", "optional");
    {
        const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
        BOOST_REQUIRE(opts);
        BOOST_CHECK(opts->extension_policy == sv2::ExtensionPolicy::ALLOW);
        // Still advertised, just not demanded.
        BOOST_CHECK(!opts->supported_extensions.empty());
        BOOST_CHECK(opts->required_extensions.empty());
    }

    m_args.ForceSetArg("-sv2extensionpolicy", "off");
    {
        const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
        BOOST_REQUIRE(opts);
        BOOST_CHECK(opts->extension_policy == sv2::ExtensionPolicy::OFF);
        // Off means not advertised at all, so a stock client sees nothing.
        BOOST_CHECK(opts->supported_extensions.empty());
        BOOST_CHECK(opts->required_extensions.empty());
    }

    m_args.ForceSetArg("-sv2extensionpolicy", "sometimes");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
}

BOOST_AUTO_TEST_CASE(powalgo_parsing)
{
    m_args.ForceSetArg("-sv2powalgo", "minotaurx");
    {
        const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
        BOOST_REQUIRE(opts);
        const std::vector<POW_TYPE> expected{POW_TYPE_MINOTAURX};
        BOOST_CHECK(opts->pow_algos == expected);
    }

    m_args.ForceSetArg("-sv2powalgo", "sha256d");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
}

BOOST_AUTO_TEST_CASE(version_rolling_is_never_offered)
{
    // Not configurable, by design. Every nVersion bit is either the algorithm
    // at 16-23, VERSIONBITS_TOP_MASK at 29-31, or BIP9 deployment space where
    // bits 2, 11, 12 and 28 are assigned and the rest is where the next
    // deployment lands. A mask that looked safe today would not stay safe, and
    // Avian's GPU and CPU algorithms have no use for the search space anyway.
    //
    // CheckSolution still honours a non-zero mask, which is what a later
    // protocol version would use; see sv2_solution_check_tests. This only
    // pins that nothing in the configuration can turn it on.
    const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
    BOOST_REQUIRE(opts);
    BOOST_CHECK_EQUAL(opts->version_rolling_mask, 0u);
}

BOOST_AUTO_TEST_CASE(no_chain_is_refused_by_default)
{
    // There used to be a guard here that refused mainnet outright, on the
    // reading that Avian's identifiers were experimental squats in Stratum
    // v2's range. They are not: an extension_type need only be unique among
    // peers that can share a connection, so Avian allocates its own and the
    // range it allocates from is asserted at compile time in messages.h.
    //
    // This case is the inverse of that one, and worth keeping as an inverse:
    // a default configuration must serve every chain, and nothing about the
    // extension identifier may single one out.
    BOOST_CHECK(sv2::ReadOptions(m_args, ChainType::MAIN));
    BOOST_CHECK(sv2::ReadOptions(m_args, ChainType::TESTNET));
    BOOST_CHECK(sv2::ReadOptions(m_args, ChainType::SIGNET));
    BOOST_CHECK(sv2::ReadOptions(m_args, ChainType::REGTEST));
}

BOOST_AUTO_TEST_CASE(port_and_certificate_validity_are_bounded)
{
    // A bare cast turned 65536 into 0, which binds an ephemeral port: the node
    // starts, reports success, and listens somewhere nobody was told about.
    m_args.ForceSetArg("-sv2port", "65536");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2port", "0");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2port", "18447");
    BOOST_CHECK(sv2::ReadOptions(m_args, ChainType::REGTEST));

    // not_valid_after is a uint32 of seconds, so a large enough validity wraps
    // and every client rejects the certificate as long expired. That presents
    // as a handshake failing for no visible reason.
    m_args.ForceSetArg("-sv2certvalidity", "1000000");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2certvalidity", "3650");
    BOOST_CHECK(sv2::ReadOptions(m_args, ChainType::REGTEST));
}

BOOST_AUTO_TEST_CASE(extension_id_override_is_development_only)
{
    // On mainnet the wire identity must come from the constant alone. A
    // runtime override would let a node look like it speaks this protocol
    // while advertising someone else's registered extension number.
    m_args.ForceSetArg("-sv2extensionid", "16572");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::MAIN));
    {
        const auto opts{sv2::ReadOptions(m_args, ChainType::REGTEST)};
        BOOST_REQUIRE(opts);
        BOOST_CHECK_EQUAL(opts->extension_id, 16572);
        // The advertised sets follow the configured id, not the default.
        const std::vector<uint16_t> expected{16572};
        BOOST_CHECK(opts->supported_extensions == expected);
    }

    // Bit 15 is the channel_msg flag, so it is not part of an identifier.
    m_args.ForceSetArg("-sv2extensionid", "32768");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));

    // The core and negotiation namespaces already have meanings.
    m_args.ForceSetArg("-sv2extensionid", "0");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
    m_args.ForceSetArg("-sv2extensionid", "1");
    BOOST_CHECK(!sv2::ReadOptions(m_args, ChainType::REGTEST));
}

BOOST_AUTO_TEST_SUITE_END()
