#!/usr/bin/env python3
# Copyright (c) 2015-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Utilities for manipulating blocks and transactions."""

from decimal import Decimal
import struct
import time
import unittest

from .address import (
    address_to_scriptpubkey,
    key_to_p2sh_p2wpkh,
    key_to_p2wpkh,
    script_to_p2sh_p2wsh,
    script_to_p2wsh,
)
from .messages import (
    CBlock,
    COIN,
    COutPoint,
    CTransaction,
    CTxIn,
    CTxInWitness,
    CTxOut,
    SEQUENCE_FINAL,
    hash256,
    ser_uint256,
    tx_from_hex,
    uint256_from_compact,
    WITNESS_SCALE_FACTOR,
    MAX_SEQUENCE_NONFINAL,
)
from .script import (
    CScript,
    CScriptNum,
    CScriptOp,
    OP_0,
    OP_RETURN,
    OP_TRUE,
)
from .script_util import (
    key_to_p2pk_script,
    key_to_p2wpkh_script,
    keys_to_multisig_script,
    script_to_p2wsh_script,
)
from .util import assert_equal

MAX_BLOCK_SIGOPS = 20000
MAX_BLOCK_SIGOPS_WEIGHT = MAX_BLOCK_SIGOPS * WITNESS_SCALE_FACTOR
MAX_STANDARD_TX_SIGOPS = 4000
MAX_STANDARD_TX_WEIGHT = 400000

# Genesis block time (regtest)
TIME_GENESIS_BLOCK = 1629951211  # Avian regtest genesis nTime

# Base future-drift limit (used by the startup "block from the future" check).
# Block *validity* on Avian regtest uses a tenth of this (DGW); tests that build
# blocks at the future boundary set that tighter value locally.
MAX_FUTURE_BLOCK_TIME = 2 * 60 * 60
# How far ahead a block may be once dual-algo is active, as on regtest: (N * T) / 20 = 1125 s
MAX_FUTURE_BLOCK_TIME_DUAL_ALGO = (90 * 5 * 60) // 20

# Coinbase transaction outputs can only be spent after this number of new blocks (network rule)
COINBASE_MATURITY = 100

# From BIP141
WITNESS_COMMITMENT_HEADER = b"\xaa\x21\xa9\xed"

NORMAL_GBT_REQUEST_PARAMS = {"rules": ["segwit"]}
VERSIONBITS_LAST_OLD_BLOCK_VERSION = 4
# Avian's lowest valid block version once assets are active (bad-version below it), and the
# version a block built here gets by default
VERSIONBITS_TOP_BITS_ASSETS = 0x30000000
MIN_BLOCKS_TO_KEEP = 288

REGTEST_RETARGET_PERIOD = 150

# Avian founder payment (consensus). Every coinbase from height > founderStartBlock
# must pay founderPercent of the block subsidy to the founder script, or the block
# is rejected with 'bad-cb-payee' (see src/founder_payment.cpp). Regtest values:
# subsidy starts at 2500 AVN and halves every 150 blocks; founder is 5% from
# height > 1, paid to P2SH 2MwTWhsKXQTpMPEGsWZCdYy7UZRECPPapM1.
AVIAN_SUBSIDY = 2500
FOUNDER_START_BLOCK = 1
FOUNDER_PERCENT = 5
FOUNDER_SCRIPT_REGTEST = CScript(bytes.fromhex('a9142e3373058519cbb944c2c73b621e4ff7b2caf97187'))

def get_block_subsidy(height, halving_period=REGTEST_RETARGET_PERIOD):
    """Avian regtest block subsidy in satoshis (GetBlockSubsidy)."""
    halvings = height // halving_period
    if halvings >= 64:
        return 0
    return (AVIAN_SUBSIDY * COIN) >> halvings

def get_founder_payment(height, fees=0, halving_period=REGTEST_RETARGET_PERIOD):
    """Founder payment in satoshis owed by a coinbase at this height.

    Consensus computes this from blockReward = fees + GetBlockSubsidy (see
    validation.cpp), so a block that includes fee-paying transactions must pay
    the founder 5% of the subsidy *and* the fees."""
    if height <= FOUNDER_START_BLOCK:
        return 0
    return (get_block_subsidy(height, halving_period) + fees) * FOUNDER_PERCENT // 100

def get_miner_reward(height, fees=0, halving_period=REGTEST_RETARGET_PERIOD):
    """What the node's coinbase pays the miner at this height, in coins (Decimal):
    the subsidy and fees less the founder payment."""
    sats = get_block_subsidy(height, halving_period) + fees - get_founder_payment(height, fees, halving_period)
    return Decimal(sats) / COIN

def get_block_fees(node, txs):
    """Fees in satoshis of txs (CTransaction), which spend coins in node's chain or each other.

    A block built with them pays the founder a share of these (see create_coinbase)."""
    values = {(tx.txid_int, n): out.nValue for tx in txs for n, out in enumerate(tx.vout)}
    fees = 0
    for tx in txs:
        for txin in tx.vin:
            key = (txin.prevout.hash, txin.prevout.n)
            if key not in values:
                coin = node.gettxout(f"{key[0]:064x}", key[1], False)
                # A missing input fails validation before the founder payment is checked
                values[key] = int(coin["value"] * COIN) if coin else 0
            fees += values[key]
        fees -= sum(out.nValue for out in tx.vout)
    return max(fees, 0)

def update_coinbase_fees(block, node, height):
    """Rebuild the coinbase of a block built here so the founder payment includes the fees of
    block.vtx[1:], which validation checks before the scripts. Call it after changing the
    transactions and before add_witness_commitment and solve."""
    block.vtx[0] = create_coinbase(height, fees=get_block_fees(node, block.vtx[1:]))
    block.hashMerkleRoot = block.calc_merkle_root()

def raise_founder_payment(block, height, fees):
    """Like update_coinbase_fees, but keep the coinbase and only raise its founder output to
    cover fees. Fine for coinbases from create_coinbase, whose miner output leaves room."""
    for txout in block.vtx[0].vout:
        if txout.scriptPubKey == FOUNDER_SCRIPT_REGTEST:
            txout.nValue = max(txout.nValue, get_founder_payment(height, fees))
    block.hashMerkleRoot = block.calc_merkle_root()

def get_miner_rewards(heights, halving_period=REGTEST_RETARGET_PERIOD):
    """The miner's coinbase total over blocks at these heights, in coins (Decimal)."""
    return sum((get_miner_reward(h, halving_period=halving_period) for h in heights), Decimal(0))

def cached_chain_heights(node_index):
    """Heights of the blocks the cached 199-block chain mines to node_index's address
    (batches of 25 in turn, see BitcoinTestFramework._initialize_chain)."""
    return [h for i in range(node_index, 8, 4) for h in range(25 * i + 1, min(25 * i + 26, 200))]

def get_mature_rewards(heights, tip_height):
    """The miner's total, in coins, over the coinbases at these heights that a wallet counts
    as mature with the chain at tip_height. In Bitcoin this is 50 per block."""
    return get_miner_rewards(h for h in heights if h <= tip_height - COINBASE_MATURITY + 1)

REGTEST_N_BITS = 0x207fffff  # difficulty retargeting is disabled in REGTEST chainparams"
REGTEST_TARGET = 0x7fffff0000000000000000000000000000000000000000000000000000000000
assert_equal(uint256_from_compact(REGTEST_N_BITS), REGTEST_TARGET)

DIFF_1_N_BITS = 0x1d00ffff
DIFF_1_TARGET = 0x00000000ffff0000000000000000000000000000000000000000000000000000
assert_equal(uint256_from_compact(DIFF_1_N_BITS), DIFF_1_TARGET)

DIFF_4_N_BITS = 0x1c3fffc0
DIFF_4_TARGET = int(DIFF_1_TARGET / 4)
assert_equal(uint256_from_compact(DIFF_4_N_BITS), DIFF_4_TARGET)

# From BIP325
SIGNET_HEADER = b"\xec\xc7\xda\xa2"

def nbits_str(nbits):
    return f"{nbits:08x}"

def target_str(target):
    return f"{target:064x}"

def create_block(hashprev=None, coinbase=None, ntime=None, *, version=None, tmpl=None, txlist=None):
    """Create a block (with regtest difficulty)."""
    block = CBlock()
    if tmpl is None:
        tmpl = {}
    block.nVersion = version or tmpl.get('version') or VERSIONBITS_TOP_BITS_ASSETS
    block.nTime = ntime or tmpl.get('curtime') or int(time.time() + 600)
    block.hashPrevBlock = hashprev or int(tmpl['previousblockhash'], 0x10)
    if tmpl and tmpl.get('bits') is not None:
        block.nBits = struct.unpack('>I', bytes.fromhex(tmpl['bits']))[0]
    else:
        block.nBits = REGTEST_N_BITS
    if coinbase is None:
        coinbase = create_coinbase(height=tmpl['height'])
    block.vtx.append(coinbase)
    if txlist:
        for tx in txlist:
            if type(tx) is str:
                tx = tx_from_hex(tx)
            block.vtx.append(tx)
    block.hashMerkleRoot = block.calc_merkle_root()
    return block

def get_witness_script(witness_root, witness_nonce):
    witness_commitment = hash256(ser_uint256(witness_root) + ser_uint256(witness_nonce))
    output_data = WITNESS_COMMITMENT_HEADER + witness_commitment
    return CScript([OP_RETURN, output_data])

def add_witness_commitment(block, nonce=0):
    """Add a witness commitment to the block's coinbase transaction.

    According to BIP141, blocks with witness rules active must commit to the
    hash of all in-block transactions including witness."""
    # First calculate the merkle root of the block's
    # transactions, with witnesses.
    witness_nonce = nonce
    witness_root = block.calc_witness_merkle_root()
    # witness_nonce should go to coinbase witness.
    block.vtx[0].wit.vtxinwit = [CTxInWitness()]
    block.vtx[0].wit.vtxinwit[0].scriptWitness.stack = [ser_uint256(witness_nonce)]

    # witness commitment is the last OP_RETURN output in coinbase
    block.vtx[0].vout.append(CTxOut(0, get_witness_script(witness_root, witness_nonce)))
    block.hashMerkleRoot = block.calc_merkle_root()


def script_BIP34_coinbase_height(height):
    if height <= 16:
        res = CScriptOp.encode_op_n(height)
        # Append dummy to increase scriptSig size to 2 (see bad-cb-length consensus rule)
        return CScript([res, OP_0])
    return CScript([CScriptNum(height)])


def create_coinbase(height, pubkey=None, *, script_pubkey=None, extra_output_script=None, fees=0, nValue=50, halving_period=REGTEST_RETARGET_PERIOD):
    """Create a coinbase transaction.

    If pubkey is passed in, the coinbase output will be a P2PK output;
    otherwise an anyone-can-spend output.

    If extra_output_script is given, make a 0-value output to that
    script. This is useful to pad block weight/sigops as needed. """
    coinbase = CTransaction()
    coinbase.nLockTime = height - 1
    coinbase.vin.append(CTxIn(COutPoint(0, 0xffffffff), script_BIP34_coinbase_height(height), MAX_SEQUENCE_NONFINAL))
    coinbaseoutput = CTxOut()
    coinbaseoutput.nValue = nValue * COIN
    if nValue == 50:
        halvings = int(height / halving_period)
        coinbaseoutput.nValue >>= halvings
        coinbaseoutput.nValue += fees
    if pubkey is not None:
        coinbaseoutput.scriptPubKey = key_to_p2pk_script(pubkey)
    elif script_pubkey is not None:
        coinbaseoutput.scriptPubKey = script_pubkey
    else:
        coinbaseoutput.scriptPubKey = CScript([OP_TRUE])
    coinbase.vout = [coinbaseoutput]
    if extra_output_script is not None:
        coinbaseoutput2 = CTxOut()
        coinbaseoutput2.nValue = 0
        coinbaseoutput2.scriptPubKey = extra_output_script
        coinbase.vout.append(coinbaseoutput2)
    # Avian: add the mandatory founder payment so the block is not rejected with
    # 'bad-cb-payee'. The miner output above is left unchanged (paying less than
    # the full subsidy to the miner is consensus-valid).
    founder_value = get_founder_payment(height, fees, halving_period)
    if founder_value > 0:
        coinbase.vout.append(CTxOut(founder_value, FOUNDER_SCRIPT_REGTEST))
    return coinbase

def create_tx_with_script(prevtx, n, script_sig=b"", *, amount, output_script=None):
    """Return one-input, one-output transaction object
       spending the prevtx's n-th output with the given amount.

       Can optionally pass scriptPubKey and scriptSig, default is anyone-can-spend output.
    """
    if output_script is None:
        output_script = CScript()
    tx = CTransaction()
    assert n < len(prevtx.vout)
    tx.vin.append(CTxIn(COutPoint(prevtx.txid_int, n), script_sig, SEQUENCE_FINAL))
    tx.vout.append(CTxOut(amount, output_script))
    return tx

def get_legacy_sigopcount_block(block, accurate=True):
    count = 0
    for tx in block.vtx:
        count += get_legacy_sigopcount_tx(tx, accurate)
    return count

def get_legacy_sigopcount_tx(tx, accurate=True):
    count = 0
    for i in tx.vout:
        count += i.scriptPubKey.GetSigOpCount(accurate)
    for j in tx.vin:
        # scriptSig might be of type bytes, so convert to CScript for the moment
        count += CScript(j.scriptSig).GetSigOpCount(accurate)
    return count

def witness_script(use_p2wsh, pubkey):
    """Create a scriptPubKey for a pay-to-witness TxOut.

    This is either a P2WPKH output for the given pubkey, or a P2WSH output of a
    1-of-1 multisig for the given pubkey. Returns the hex encoding of the
    scriptPubKey."""
    if not use_p2wsh:
        # P2WPKH instead
        pkscript = key_to_p2wpkh_script(pubkey)
    else:
        # 1-of-1 multisig
        witness_script = keys_to_multisig_script([pubkey])
        pkscript = script_to_p2wsh_script(witness_script)
    return pkscript.hex()

def create_witness_tx(node, use_p2wsh, utxo, pubkey, encode_p2sh, amount):
    """Return a transaction (in hex) that spends the given utxo to a segwit output.

    Optionally wrap the segwit output using P2SH."""
    if use_p2wsh:
        program = keys_to_multisig_script([pubkey])
        addr = script_to_p2sh_p2wsh(program) if encode_p2sh else script_to_p2wsh(program)
    else:
        addr = key_to_p2sh_p2wpkh(pubkey) if encode_p2sh else key_to_p2wpkh(pubkey)
    if not encode_p2sh:
        assert_equal(address_to_scriptpubkey(addr).hex(), witness_script(use_p2wsh, pubkey))
    return node.createrawtransaction([utxo], {addr: amount})

def send_to_witness(use_p2wsh, node, utxo, pubkey, encode_p2sh, amount, sign=True, insert_redeem_script=""):
    """Create a transaction spending a given utxo to a segwit output.

    The output corresponds to the given pubkey: use_p2wsh determines whether to
    use P2WPKH or P2WSH; encode_p2sh determines whether to wrap in P2SH.
    sign=True will have the given node sign the transaction.
    insert_redeem_script will be added to the scriptSig, if given."""
    tx_to_witness = create_witness_tx(node, use_p2wsh, utxo, pubkey, encode_p2sh, amount)
    if (sign):
        signed = node.signrawtransactionwithwallet(tx_to_witness)
        assert "errors" not in signed or len(["errors"]) == 0
        return node.sendrawtransaction(signed["hex"])
    else:
        if (insert_redeem_script):
            tx = tx_from_hex(tx_to_witness)
            tx.vin[0].scriptSig += CScript([bytes.fromhex(insert_redeem_script)])
            tx_to_witness = tx.serialize().hex()

    return node.sendrawtransaction(tx_to_witness)

class TestFrameworkBlockTools(unittest.TestCase):
    def test_create_coinbase(self):
        height = 20
        coinbase_tx = create_coinbase(height=height)
        assert_equal(CScriptNum.decode(coinbase_tx.vin[0].scriptSig), height)
