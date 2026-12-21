# RIP-25 Addendum A: Post-Quantum Assets

- **Status:** Draft for discussion. Not normative, not implemented.
- **Extends:** [RIP-25](rip-25.md), which stays frozen and is not changed by this document.
- **Deployment:** a new BIP9 deployment (bit 13 proposed), effective only where `mldsa44` (bit 11)
  is also active.
- **Based on:** Ravencoin PR #1330 (RavenProject/Ravencoin, head `2819fbae5`, open and unreviewed),
  `doc/RIP-0025-PQ-Assets-Followup.md` sections 13 to 20.

RIP-25 gives AVN a quantum-resistant output type and leaves assets out of scope ("specified
separately in later revisions"). This addendum proposes how assets, owner tokens, restricted assets
and qualifiers gain the same protection. It adopts the construction Ravencoin's PR uses for its
own assets so that the two chains, which share the asset system, stay compatible for wallets and
tooling. Part B lists the other RIP-25 follow-ups that came out of the same review.

## Part A: Assets

### A.1 Why a RIP-25 address does not protect assets

Every spendable asset output is a pay-to-pubkey-hash (P2PKH) script with the asset data appended:

```
OP_DUP OP_HASH160 <20-byte key hash> OP_EQUALVERIFY OP_CHECKSIG
OP_AVN_ASSET <asset payload> OP_DROP
```

`CScript::IsAssetScript` recognises an asset only when `OP_AVN_ASSET` is at byte 25
(`src/script/script.cpp:434`), directly after that 25-byte prefix. An asset therefore always sits
behind a secp256k1 key, whatever the wallet's AVN addresses are. A holder who moves their AVN to
RIP-25 addresses still holds every asset, every owner token (`NAME!`) and every qualifier under
ECDSA.

Owner tokens matter most. Whoever holds `NAME!` can reissue the asset (when reissuable), create
sub-assets and unique assets, and administer the restricted asset `$NAME` (freezes, verifier
strings). Stealing one owner token takes control of the whole asset family.

### A.2 Forms that do not work on Avian

**A witness v2 program with the asset appended.** `OP_2 <32-byte program> OP_AVN_ASSET <payload>
OP_DROP` is not a witness program (a witness program must be the entire script), `OP_AVN_ASSET`
does nothing when the script runs, and the asset marker is in the wrong place. Today's consensus
rejects any output with `OP_AVN_ASSET` anywhere but byte 25 or byte 0
(`bad-txns-op-avn-asset-not-in-right-script-location`, `src/consensus/tx_verify.cpp:821`).
Allowing it would be a hard fork, and recognising it without new spend rules would make the asset
anyone-can-spend.

**A witness on the asset input.** An asset output is not a witness program, and nodes reject
witness data on a non-witness input. A rule that accepted one would also be a hard fork.

**Hiding the asset from older nodes.** Asset balances are consensus. Every asset's inputs and
outputs must match exactly, and so must the set of assets on each side
(`src/consensus/tx_verify.cpp:831-848`). An output older nodes do not recognise as an asset makes
the transaction look like it destroys assets, and they reject it.

**Tags and freezes for a 32-byte program.** Qualifier tags and address restrictions name an
address with a fixed 20-byte push, `OP_AVN_ASSET 0x14 <20-byte hash> <data>`
(`CScript::IsNullAssetTxDataScript`, `src/script/script.cpp:573`; `src/script/solver.cpp:243-249`).
They cannot name a 32-byte RIP-25 program.

### A.3 Proposed output format

A PQ asset output keeps the asset marker at byte 25 and a 20-byte identifier at bytes 3 to 22,
exactly where P2PKH puts its key hash:

```
OP_1 OP_1 0x14 <HASH160(P)> OP_DROP OP_DROP          (25 bytes)
OP_AVN_ASSET <asset payload push> <P>                 (P: 32 raw bytes in place of OP_DROP)
```

`P` is the 32-byte RIP-25 witness program, `SHA256(ML-DSA-44 public key)`. The payload push is the
same 1-byte or `OP_PUSHDATA1` push today's asset outputs use.

What follows from the layout on Avian:

- `IsAssetScript` finds the marker at byte 25 and classifies the output as today
  (`src/script/script.cpp:431-477`). `Solver` takes bytes 3 to 22 as the destination for any asset
  script without checking the P2PKH opcodes (`src/script/solver.cpp:171-176`), so it reads
  `HASH160(P)`. Asset accounting, the address index, qualifier tags, freezes and verifier strings
  all work on that 20-byte identifier unchanged, and A.2's tag problem does not arise.
- The prefix runs to a single true stack item with an empty scriptSig, and the interpreter treats
  every byte after `OP_AVN_ASSET` as data (`src/script/script.cpp:367-379`). A node without this
  addendum sees an ordinary asset output that anyone can spend. Like RIP-25 itself, the rule is a
  soft fork.
- A transfer that carries a message must also carry its 8-byte expiry (zero if none) before `P`.
  Without it an older parser would read the first 8 bytes of `P` as the expiry.
- A valid output requires the identifier to equal `HASH160(P)`. This stops a sender from pairing
  a qualified or unfrozen identifier with a program it does not belong to.

### A.4 Spending rule

Let `H` be the first block at which both this deployment and `mldsa44` are active. A transaction
that spends a PQ asset output created at height `H` or later must:

1. leave the asset input's scriptSig empty; and
2. also spend a native RIP-25 output (witness v2) whose program equals the asset output's `P`: the
   **anchor**. One anchor may cover several asset inputs that share the same `P`; each different
   `P` needs its own anchor.

The anchor is verified by RIP-25 as it stands. Its signature uses `SIGHASH_ALL | SIGHASH_FORKID`
over a BIP143-style digest that commits to every input's outpoint and to every output. It
therefore covers the asset input being spent and where the asset goes. A quantum attacker with
only the old ECDSA key cannot produce the anchor signature, and no ECDSA signature is needed.

The rule is decided by the height that **created** the asset output, not the height that spends
it:

- A lookalike output created before `H` was valid under the old rules and stays spendable under
  them. Applying the anchor rule at spend time would lock coins that were valid when made, and
  could split nodes after a reorg or reindex.
- Mempool policy rejects new lookalikes before `H`, and wallets never show one as protected.
- A mempool parent counts as created at the next block's height.

The check needs the coins being spent, so it runs as a contextual block check, like the asset
balance check. Script-cache and `assumevalid` shortcuts must not skip it, and the anchor's ML-DSA
verification must still run under `assumevalid` when an asset depends on it.

### A.5 Asset classes

| Class | Effect |
|---|---|
| Asset, sub-asset, unique asset | Issue and transfer to the PQ form. |
| Owner token `NAME!` | Same form; reissue and sub-asset issuance need the anchor. |
| Restricted asset `$NAME` | Transfers to the PQ form. Freezes and verifier checks apply to `HASH160(P)`. |
| Qualifier `#NAME` | Same form; tagging an address writes `HASH160(P)` in the existing 20-byte layout. |
| Messages (transfer with IPFS hash or txid) | Same form, explicit expiry before `P` (A.3). |

### A.6 Existing assets and owner tokens

Activation protects no existing output. A holder protects an asset or owner token by transferring
it to a PQ asset output while the ECDSA key is still safe. After that, consensus accepts only the
ML-DSA-authorised path for it.

- There is no automatic or retroactive migration. Nothing can tell the rightful holder from
  someone who already has the old key.
- Once ECDSA is practically breakable, a migration can be raced in the mempool (see B.3), so owner
  tokens should move first.
- Unmigrated outputs stay spendable with ECDSA, with no deadline (but see B.4).

### A.7 Wallet

- **Never display the identifier as a payment address.** Encoded with the P2PKH prefix,
  `HASH160(P)` looks like an ordinary Avian address but has no private key, so AVN sent to it is
  lost for good. Ravencoin shows a composite `assetID|PQ` destination that carries both the
  identifier and the RIP-25 address. Avian should adopt the same text form, so that one string
  means the same thing on both chains.
- **Keys:** they come from the existing `mldsa44()` descriptor and its RIP-25 derivation; there is
  nothing new to back up.
- **Anchors:** a protected spend fails without a funded anchor. The wallet should keep one per
  program it holds assets under, and return change to it. Ravencoin's section 17 lists the gaps it
  hit: exact-fee and dust spends with no change, several programs in one transaction, explicit
  change addresses, and ordinary AVN payments that select the last anchor. Avian should decide
  whether to reserve anchors from coin selection, not discover these gaps one at a time.
- **Raw transactions:** `fundrawtransaction` must add the matching anchors for PQ asset inputs, or
  refuse.

### A.8 To prove on Avian before adoption

Ravencoin's evidence is for Ravencoin. These points depend on Avian's own code. Items 1 and 2 were
tested on 2026-12-21 (see A.8.1); the rest are open.

1. **Old parsers ignore the 32-byte tail.** Passed on 4.2.1 and 5.x for every payload type
   tested, including the Avian-only ANS field.
2. **Policy:** passed. Both versions accept a PQ asset output, and an empty-scriptSig spend of
   one, into the mempool.
3. **ANS v2:** `IsAssetScript` intentionally does not match an `OP_PUSHDATA2` payload until ANS v2
   activates (`src/script/script.cpp:447-455`). The PQ form must use the same push rules, and the
   two deployments' order must be defined.
4. **Offline signing:** the anchor's digest commits to the asset input's outpoint but not to its
   asset amount. A signer without the previous transactions cannot see which assets it moves.
   Decide whether PSBT must carry the full previous transactions for asset inputs.
5. **New asset outputs after `H`: required or optional?** Ravencoin makes the PQ form mandatory
   for every new spendable asset output at `H`, so an asset that moves after `H` is protected from
   then on. RIP-25 left AVN migration voluntary. Requiring it here forces every asset tool and
   exchange to upgrade by `H`.

#### A.8.1 Compatibility test, 4.2.1 and 5.x

Two unpeered regtest nodes ran the 4.2.1 release and 5.x main (`a1c57867c`). Each case was built
as an ordinary asset transaction, its outputs rewritten to the A.3 form, and sent to both
mempools. The miner alternated between the two nodes, and each block was passed to the other node
with `submitblock`. Neither node enforces this addendum, so the test shows how existing nodes treat
the form. The anchor rule was not exercised.

| Case | Both mempools | Other node took the block | Fields agree |
|---|---|---|---|
| Issue, owner token and asset in PQ form | yes | yes | yes |
| Issue with IPFS hash | yes | yes | yes |
| Issue with IPFS hash and ANS ID (`.AVN` name) | yes | yes | yes |
| Transfer, no message | yes | yes | yes |
| Transfer, message and expiry | yes | yes | yes |
| Transfer, message, expiry written as 8 zero bytes | yes | yes | yes |
| Reissue, owner token returned in PQ form | yes | yes | yes |
| Spend of a PQ asset output, empty scriptSig | yes | yes | yes |
| Spend of a PQ owner token and asset, empty scriptSig | yes | yes | yes |

"Fields agree" compares the decoded name, amount, message and expiry of each output, the
unspent-output view, and `getassetdata` after mining.

A message transfer **without** the expiry field was also tested, as a deliberately malformed case.
Both versions read the first 8 bytes of `P` as the expiry and agree on the wrong value. This
confirms the explicit-expiry rule in A.3.

Notes on the setup:

- 5.x ties ANS to the `ansv2` deployment, which is not active on regtest. The ANS case was run with
  `-vbparams=ansv2:-1:9223372036854775807` on 5.x. 4.2.1 has ANS active on regtest from genesis.
- 4.2.1's `createrawtransaction` cannot build a transfer with a message, so those outputs were
  assembled directly.
- The only differences seen were display, present on legacy outputs too:
  - 4.2.1 prints a meaningless `expire_time` on issue outputs;
  - 5.x leaves `ans_id` out of `decoderawtransaction` and lays out ANS data differently in
    `getassetdata`.

### A.9 Activation and tests

- A dedicated deployment, not a reuse of `mldsa44`. Reusing it would make upgraded nodes enforce
  a rule that RIP-25 nodes already in the field do not. Bit 13 is unused on Avian
  (`src/kernel/chainparams.cpp`).
- `H` is the later of the two activation heights.
- Required before activation: valid and invalid vectors for every asset class; boundary tests from
  `H-2` to `H+2`; reorgs across `LOCKED_IN` and `ACTIVE`; restart and invalidate/reconsider; miner
  template against block validation; parser differential and fuzz tests over the new form.
- Because this is a soft fork, 4.x nodes keep following the chain without enforcing it. Mining
  pools must run 5.x, which is already a prerequisite for activating RIP-25 on mainnet.

## Part B: Other RIP-25 follow-ups

These came from comparing RIP-25 with Radiant's REP-0006 draft. Each is a candidate for its own
addendum.

**B.1 Room for a second scheme.** RIP-25 defines witness v2 with a 32-byte program as ML-DSA-44
only. Bitcoin's draft BIP 360 (P2MR) also uses witness v2 with a 32-byte program. A later
hash-based scheme (SLH-DSA, see B.5) would need a different witness version or program length.
Decide, before mainnet activation, whether to keep v2 or to choose an encoding that leaves room.

**B.2 Post-quantum scripts.** RIP-25 outputs are single-key only. There is no post-quantum
multisig, timelock or other script. This is the largest functional gap for custody after
activation.

**B.3 Migration exposure.** Spending an ECDSA output reveals its public key in the mempool. Once
ECDSA is practically breakable, an attacker can race any migration, including the asset
migrations in A.6. A commit-then-reveal migration path should be considered before that point,
not after.

**B.4 Coins with keys already on chain.** Outputs whose public key is already published (reused
addresses, pay-to-pubkey outputs) stay spendable with ECDSA forever. Neither RIP-25 nor this
addendum takes a position. Proposals elsewhere to freeze such coins are contentious, but Avian
should decide on a policy before mainnet activation.

**B.5 Fallback scheme.** If ML-DSA were broken, a hash-based scheme such as SLH-DSA would give
holders somewhere to move. A hybrid ECDSA plus ML-DSA output gives no protection once ECDSA
falls, so a hash-based fallback is the better hedge.

## References

- [RIP-25](rip-25.md), frozen specification of ML-DSA-44 outputs for AVN
- Ravencoin PR #1330, `doc/RIP-0025-PQ-Assets-Followup.md` (head `2819fbae5`)
- Radiant REP-0006, Post-Quantum Cryptography Upgrade Path (draft)
- BIP141, BIP143, BIP350; draft BIP 360 (P2MR); NIST FIPS 204 (ML-DSA), FIPS 205 (SLH-DSA)
