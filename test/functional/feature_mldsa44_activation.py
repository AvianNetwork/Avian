#!/usr/bin/env python3
# Copyright (c) 2026 The Avian Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test relay of ML-DSA-44 (witness v2) outputs around activation (RIP-25).

The deployment goes through version bits signalling here instead of being
always active. Until the next block enforces ML-DSA-44, a witness v2 output
can be spent by anyone, so:
- transactions creating one are not relayed, though a block may still hold one;
- from the last block before activation they are relayed;
- a reorg back before activation removes them from the mempool;
- the dust limit for them is based on the size of an ML-DSA-44 spend.
"""

from decimal import Decimal
import time

from test_framework.segwit_addr import encode_segwit_address
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_raises_rpc_error,
)

FEE = Decimal("0.001")
# (43-byte output + 975-byte ML-DSA-44 input) at the default 3,000 sat/kvB
PQ_DUST_LIMIT = Decimal("0.00003054")


class MLDsa44ActivationTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-vbparams=mldsa44:0:9223372036854775807", "-acceptnonstdtxn=0"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def pq_active(self):
        return self.nodes[0].getdeploymentinfo()["deployments"]["mldsa44"]["active"]

    def mine(self, count=1):
        """Blocks 30 seconds apart, so the regtest difficulty stays at its minimum."""
        node = self.nodes[0]
        for _ in range(count):
            self.mocktime += 30
            node.setmocktime(self.mocktime)
            self.generate(node, 1)
        return node.getbestblockhash()

    def pay(self, address, amount):
        """A signed transaction paying amount to address from an unused wallet coin."""
        node = self.nodes[0]
        utxo = node.listunspent()[0]
        node.lockunspent(False, [{"txid": utxo["txid"], "vout": utxo["vout"]}])
        outputs = {address: amount, node.getnewaddress("", "legacy"): utxo["amount"] - amount - FEE}
        raw = node.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"]}], outputs)
        signed = node.signrawtransactionwithwallet(raw)
        assert signed["complete"]
        return signed["hex"]

    def run_test(self):
        node = self.nodes[0]
        miner = node.getnewaddress("", "legacy")
        # About 450 blocks are mined, ending before the present
        self.mocktime = int(time.time()) - 450 * 30
        # Deployments are listed once the chain is a signalling period (144) deep
        self.mine(150)

        hrp = node.getnewaddress("", "bech32").rsplit("1", 1)[0]
        pq_addr = encode_segwit_address(hrp, 2, bytes(range(32)))
        assert_equal(node.validateaddress(pq_addr)["witness_version"], 2)

        self.log.info("Before activation a transaction creating a PQ output is not relayed")
        assert not self.pq_active()
        tx = self.pay(pq_addr, Decimal("1"))
        res = node.testmempoolaccept([tx])[0]
        assert_equal(res["allowed"], False)
        assert_equal(res["reject-reason"], "pq-output-before-activation")
        assert_raises_rpc_error(-26, "pq-output-before-activation", node.sendrawtransaction, tx)

        self.log.info("It is still valid in a block: the rule is relay policy, not consensus")
        self.restart_node(0, extra_args=[self.extra_args[0][0], "-acceptnonstdtxn=1"])
        txid = node.sendrawtransaction(tx)
        assert txid in node.getblock(self.mine())["tx"]
        self.restart_node(0)

        self.log.info("Signal until the next block enforces ML-DSA-44")
        while not self.pq_active():
            self.mine()
        boundary = node.getblockcount()
        assert_equal(node.getdeploymentinfo(node.getblockhash(boundary))["deployments"]["mldsa44"]["bip9"]["status"], "locked_in")

        self.log.info("From the last block before activation it is relayed")
        tx1 = self.pay(pq_addr, Decimal("1"))
        assert_equal(node.testmempoolaccept([tx1])[0]["allowed"], True)
        txid1 = node.sendrawtransaction(tx1)

        self.log.info("The dust limit for a PQ output is the cost of an ML-DSA-44 spend")
        res = node.testmempoolaccept([self.pay(pq_addr, PQ_DUST_LIMIT - Decimal("0.00000001"))])[0]
        assert_equal(res["allowed"], False)
        assert_equal(res["reject-reason"], "dust")
        assert_equal(node.testmempoolaccept([self.pay(pq_addr, PQ_DUST_LIMIT)])[0]["allowed"], True)

        self.mine()
        assert_equal(node.gettransaction(txid1)["confirmations"], 1)
        tx2 = self.pay(pq_addr, Decimal("1"))
        txid2 = node.sendrawtransaction(tx2)
        assert txid2 in node.getrawmempool()

        self.log.info("A reorg back before activation removes PQ outputs from the mempool")
        boundary_hash = node.getblockhash(boundary)
        node.invalidateblock(boundary_hash)
        assert not self.pq_active()
        mempool = node.getrawmempool()
        assert txid1 not in mempool  # from the disconnected block
        assert txid2 not in mempool  # already waiting in the mempool

        self.log.info("Reconnecting the chain activates the rule again")
        node.reconsiderblock(boundary_hash)
        assert self.pq_active()
        assert_equal(node.gettransaction(txid1)["confirmations"], 1)
        assert_equal(node.sendrawtransaction(tx2), txid2)


if __name__ == "__main__":
    MLDsa44ActivationTest(__file__).main()
