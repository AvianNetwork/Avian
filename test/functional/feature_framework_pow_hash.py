#!/usr/bin/env python3
# Copyright (c) 2026 The Avian Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test the framework's block hash against the node.

On Avian the block hash is the proof-of-work hash: X16R up to the regtest
switch time (genesis + 1), then X16RT or MinotaurX by the type in the block
version. The framework computes it with the x16r_hash, x16rt_hash and
minotaurx_hash modules; blocks it builds and solves must be the node's blocks.
"""

from test_framework.blocktools import create_block
from test_framework.messages import (
    CBlockHeader,
    DUAL_ALGO_TIME,
    POW_TYPE_MINOTAURX,
    POW_TYPE_X16RT,
    from_hex,
)
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal


class FrameworkPowHashTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def check_mined(self, pow_type):
        node = self.nodes[0]
        for block_hash in self.generate(node, 5):
            header = from_hex(CBlockHeader(), node.getblockheader(block_hash, False))
            assert_equal((header.nVersion >> 16) & 0xFF, pow_type)
            assert_equal(header.hash_hex, block_hash)

    def check_built(self, pow_type):
        node = self.nodes[0]
        tmpl = node.getblocktemplate({"rules": ["segwit"]})
        block = create_block(tmpl=tmpl)
        assert_equal((block.nVersion >> 16) & 0xFF, pow_type)
        block.solve()
        assert_equal(node.submitblock(block.serialize().hex()), None)
        assert_equal(node.getbestblockhash(), block.hash_hex)

    def run_test(self):
        self.log.info("An X16R block on genesis, at the switch time, built by the framework is accepted")
        node = self.nodes[0]
        block = create_block(tmpl=node.getblocktemplate({"rules": ["segwit"]}), ntime=DUAL_ALGO_TIME)
        block.solve()
        assert_equal(node.submitblock(block.serialize().hex()), None)
        assert_equal(node.getbestblockhash(), block.hash_hex)

        self.log.info("X16RT blocks mined by the node have the framework's hash")
        self.check_mined(POW_TYPE_X16RT)
        self.log.info("An X16RT block built and solved by the framework is accepted")
        self.check_built(POW_TYPE_X16RT)

        self.restart_node(0, extra_args=["-powalgo=minotaurx"])
        self.log.info("MinotaurX blocks mined by the node have the framework's hash")
        self.check_mined(POW_TYPE_MINOTAURX)
        self.log.info("A MinotaurX block built and solved by the framework is accepted")
        self.check_built(POW_TYPE_MINOTAURX)


if __name__ == "__main__":
    FrameworkPowHashTest(__file__).main()
