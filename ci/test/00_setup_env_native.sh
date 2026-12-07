#!/usr/bin/env bash
#
# Copyright (c) 2019-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

export LC_ALL=C.UTF-8

export CONTAINER_NAME=ci_native
export CI_IMAGE_NAME_TAG="mirror.gcr.io/ubuntu:24.04"
export NO_DEPENDS=1
export PACKAGES="cmake ninja-build pkgconf libboost-dev libevent-dev libsqlite3-dev libzmq3-dev qt6-base-dev qt6-tools-dev qt6-l10n-tools libqrencode-dev capnproto libcapnp-dev python3-pip python3-dev python3-zmq"
# The functional test framework computes Avian's block hash (the proof-of-work hash) with
# these C extensions, built here from source. pycapnp is for interface_ipc.
export PIP_PACKAGES="--break-system-packages git+https://github.com/AvianNetwork/x16r_hash git+https://github.com/AvianNetwork/x16rt_hash git+https://github.com/AvianNetwork/minotaurx_hash pycapnp==2.2.4"
export RUN_UNIT_TESTS=true
# The whole functional suite. feature_loadblock is left out: it hangs because
# contrib/linearize identifies blocks by SHA256d, not Avian's PoW hash.
export RUN_FUNCTIONAL_TESTS=true
export TEST_RUNNER_EXTRA="--exclude feature_loadblock.py"
export GOAL="install"
# RIP-25 (feat/rip-25-keygen): build liboqs from source and build WITH_LIBOQS=ON so the
# ML-DSA-44 code and its tests (pqkey_tests, mldsa44_sighash_tests) are actually exercised.
# 03_test_script.sh builds liboqs when BUILD_LIBOQS=true; the version is pinned to match
# depends/packages/liboqs.mk. WITH_LIBOQS defaults ON and is a hard error if liboqs is
# missing, so the install must precede cmake.
export BUILD_LIBOQS=true
export LIBOQS_VERSION=0.16.0
export LIBOQS_REQUIRE_BACKEND=X86_64
# ENABLE_IPC=ON so the multiprocess Mining interface and its Cap'n Proto schema are
# actually compiled. Without it, src/ipc and the ipc_tests round-trip are built by
# nobody, and a schema that no longer matches node::BlockCreateOptions passes CI.
# BUILD_TESTS defaults OFF, so it must be enabled explicitly or test_avian is never built
# and ctest finds no tests to run. BUILD_GUI_TESTS is forced OFF: the Qt GUI test suite
# (test_avian-qt) is not yet localized to Avian; the GUI itself is still built (BUILD_GUI=ON).
# avian-tx, avian-util and avian-wallet are built for their functional tests (tool_utils, tool_wallet).
export AVIAN_CONFIG="-DBUILD_GUI=ON -DBUILD_GUI_TESTS=OFF -DWITH_ZMQ=ON -DENABLE_IPC=ON -DWERROR=ON -DBUILD_TESTS=ON -DWITH_LIBOQS=ON -DBUILD_TX=ON -DBUILD_UTIL=ON -DBUILD_WALLET_TOOL=ON"
