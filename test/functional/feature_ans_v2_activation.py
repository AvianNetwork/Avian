#!/usr/bin/env python3
# Copyright (c) 2026 The Avian Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test ANS IDs around activation of ANS v2 by version bits signalling (AIP-0009).

Regtest leaves ANS v2 to signalling (start time 0, period 144), so it activates
at block 432. An asset with an ANS ID:
- is refused until the next block has ANS v2 active, and taken from then on;
- stays usable after a restart, before any new block arrives;
- is refused by the mempool, and cannot be mined, after a reorg back before activation.
"""

import time

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_raises_rpc_error,
)

ACTIVATION_HEIGHT = 432
NOT_DEPLOYED = "ANS IDs not allowed when they are not deployed."
RPC_NOT_ACTIVE = "ANS not active on this network."


class ANSv2ActivationTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def ans_status(self):
        return self.nodes[0].getdeploymentinfo()["deployments"]["ansv2"]

    def mine(self, count=1):
        """Blocks 30 seconds apart, so the regtest difficulty stays at its minimum."""
        node = self.nodes[0]
        for _ in range(count):
            self.mocktime += 30
            node.setmocktime(self.mocktime)
            self.generate(node, 1)
        return node.getbestblockhash()

    def mine_to(self, height):
        self.mine(height - self.nodes[0].getblockcount())

    def issue_ans(self, name):
        node = self.nodes[0]
        address = node.getnewaddress("", "legacy")
        return node.issue(name, 1, address, "", 0, True, False, "", True, "ANS0" + address)

    def run_test(self):
        node = self.nodes[0]
        self.mocktime = int(time.time()) - 500 * 30

        self.log.info("Before activation an ANS ID is refused")
        self.mine_to(ACTIVATION_HEIGHT - 2)
        assert_equal(self.ans_status()["bip9"]["status"], "locked_in")
        assert_raises_rpc_error(-32602, RPC_NOT_ACTIVE, self.issue_ans, "EARLY.AVN")

        self.log.info("From the block before activation it is taken, and mined into the first active block")
        self.mine()
        txid = self.issue_ans("FIRST.AVN")[0]
        assert txid in node.getrawmempool()
        activation_block = self.mine()
        assert_equal(node.getblockcount(), ACTIVATION_HEIGHT)
        assert self.ans_status()["active"]
        assert txid in node.getblock(activation_block)["tx"]
        data = node.getassetdata("FIRST.AVN")
        assert_equal(data["has_ans"], 1)
        assert data["ans_id"].startswith("ANS0")

        self.log.info("After a restart it is taken before any new block arrives")
        self.restart_node(0)
        node.setmocktime(self.mocktime)
        txid_restart = self.issue_ans("RESTART.AVN")[0]
        assert txid_restart in node.getrawmempool()
        self.mine()

        self.log.info("After a reorg back before activation the mempool refuses it")
        signed = node.gettransaction(txid)["hex"]
        last_locked_in = node.getblockhash(ACTIVATION_HEIGHT - 1)
        node.invalidateblock(last_locked_in)
        assert_equal(node.getblockcount(), ACTIVATION_HEIGHT - 2)
        assert not self.ans_status()["active"]
        assert txid not in node.getrawmempool()
        # The wallet set its lock time to the height it was made at, which is not final here;
        # with lock time 0 only the ANS rule can refuse it
        signed = node.signrawtransactionwithwallet(signed[:-8] + "00000000")["hex"]
        assert_raises_rpc_error(-26, NOT_DEPLOYED, node.sendrawtransaction, signed)
        assert_raises_rpc_error(-32602, RPC_NOT_ACTIVE, self.issue_ans, "LATE.AVN")

        self.log.info("and a block holding it before activation is invalid")
        assert_raises_rpc_error(-25, NOT_DEPLOYED, self.generateblock, node, output=node.getnewaddress(), transactions=[signed])

        self.log.info("Back on the active chain it is valid again")
        node.reconsiderblock(last_locked_in)
        assert_equal(node.getblockcount(), ACTIVATION_HEIGHT + 1)
        assert_equal(node.getassetdata("FIRST.AVN")["has_ans"], 1)
        assert_equal(node.getassetdata("RESTART.AVN")["has_ans"], 1)


if __name__ == "__main__":
    ANSv2ActivationTest(__file__).main()
