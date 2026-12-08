v5.0.7 Release Notes
====================

Avian Core version v5.0.7 is now available from:

  <https://github.com/AvianNetwork/Avian/releases>

This release restores one more block rule of 4.2.1, the minimum block version
once assets are active, and lets nodes download a valid block larger than
4,000,000 bytes, which no earlier release could. It also brings four security
fixes from Bitcoin Core 30.4 and 30.5, fixes to the asset database, the wallet,
PSBTs and the asset pages of the GUI, a new splash screen and application icon,
and new sync hints.

Every node should upgrade, pools first. A 5.x node up to v5.0.6 accepts a block
with a version below `0x30000000` that 4.2.1 nodes refuse.

Please report bugs using the issue tracker at GitHub:

  <https://github.com/AvianNetwork/Avian/issues>

How to Upgrade
==============

If you are running an older version, shut it down. Wait until it has completely
shut down (which might take a few minutes in some cases), then run the
installer (on Windows) or just copy over `/Applications/Avian-Qt` (on macOS)
or `aviand`/`avian-qt` (on Linux).

No reindex or resync is required. Upgrading from v5.0.5 or v5.0.6 does not
rebuild the asset database. Upgrading from v5.0.0 to v5.0.4 rebuilds it once
at the first start, as v5.0.5 did; see the v5.0.5 notes, including what a
pruned node has to do.

`powcache.dat` is written in a new format at the first shutdown. An earlier
release does not read it and starts with an empty cache, which costs time only
on a `-reindex`.

### Activation

The block version rule has no activation height of its own: it applies from
the assets upgrade, as in 4.2.1. Every mainnet block since then meets it: the
chain was synced from genesis to block 5,456,935 with the rule in place and no
block was refused, so a node that upgrades stays on the chain it is on.

Compatibility
=============

Avian Core is supported and tested on operating systems using the
Linux Kernel 3.17+, macOS 13+, and Windows 10+. Avian Core should also
work on most other Unix-like systems but is not as frequently tested on
them. It is not recommended to use Avian Core on unsupported systems.

Notable changes
===============

Block size and the network
--------------------------

A block may serialize to 8,000,000 bytes, and a node refused any message of
more than 4,000,000. A valid block between the two could not be downloaded: a
node that had to fetch it whole, one that was syncing or did not have its
transactions, dropped the peer that sent it and stayed at the block before.
4.2.1 and the 5.x releases up to 5.0.6 have the same two limits.

- A node accepts a message as large as the largest block.
- The default of `-blockmaxweight` is 4,000,000, half of what the consensus
  rules allow; it was 8,000,000. A block of that weight serializes to less
  than 4,000,000 bytes, so a template built with the default reaches nodes of
  the earlier releases too. The consensus limits are unchanged.

Miners and pools should build no larger block while nodes of the earlier
releases are in use: on a release before this one, start the node that builds
the templates with `-blockmaxweight=4000000`. The default can go back to the
full weight once the network has upgraded.

Block version
-------------

Once assets are active, a block whose version is below `0x30000000` is
refused (`bad-version`), as 4.2.1 refuses it. The 5.x releases up to 5.0.6
left the rule out, so they accepted a block that 4.2.1 nodes refuse and could
follow a chain the rest of the network did not.

The rule depends on the block's parent alone: it applies when the parent's
time is past the assets upgrade time, the same test that sets the version a
miner builds. A node syncing from genesis or reindexing therefore judges each
block as a synced node does. Every mainnet block since activation meets it; a
sync from genesis with this release refused none.

Templates from `getblocktemplate` and the Stratum v2 provider carry a version
that meets the floor. Mining software that sets the version itself instead of
taking the template's must use `0x30000000` or higher; Bitcoin's usual
`0x20000000` is refused.

Network
-------

Four fixes from Bitcoin Core 30.4 and 30.5, each published there with a
security advisory. The first is the one that matters most to Avian.

- On Windows and macOS a peer could make the node run out of memory by sending
  TCP urgent data. The node stops reading from a peer while that peer's
  messages wait to be processed; with urgent data pending it read on all the
  same and kept what it read. The network thread also had no rest for as long
  as the urgent byte was pending. Linux was not affected. (Bitcoin Core #36665
  and #36716, CVE-2026-117350.)
- Positions in the block and undo files are held in 64 bits. An undo file has
  no size limit, and a miner could build blocks whose undo data take it past
  4 GiB, or 2 GiB on Windows. From there the position recorded for undo data
  was wrong, and a reorganization of such a block stopped the node until a
  `-reindex`. The files on disk are unchanged. (#36669, CVE-2026-117346.)
- A peer that has left the node's send buffer full for 20 minutes is
  disconnected. In Bitcoin Core a peer too old to answer pings could stay
  connected without reading while the announcements queued for it grew. Avian
  does not accept peers that old, so this bounds a case that was not open
  here. (#36667, CVE-2026-117349.)
- An `inv` message naming the same transaction more than once is handled once
  for that transaction. In Bitcoin Core a message repeating the id of an
  orphan transaction stalled the node for seconds. That route needs wtxid
  relay, which Avian nodes now negotiate with each other (see below), so the
  fix covers connections between nodes of this release. (#35878,
  CVE-2026-117348.)

The node announces protocol version 70035; 5.x releases up to 5.0.6 announced
70034. Two nodes of this release now turn on with each other what the earlier
ones left off, because each took the other for a 4.x node:

- wtxid-based transaction relay (BIP339);
- relay of Tor v3, I2P and CJDNS addresses (`addrv2`, BIP155);
- transaction reconciliation (Erlay, BIP330), where it is enabled with the
  debug option `-txreconciliation`.

4.x nodes penalize the messages that turn these on, so they are sent only to
peers announcing 70035 or higher. 4.x nodes and 5.x nodes up to 5.0.6
announce 70034 and are sent what they were sent before. `getnetworkinfo`
reports `protocolversion` 70035.

A node that had left initial block download but was more than 5,760 blocks
behind, such as one started after some days offline, was disconnected by
pruned peers. A pruned peer serves only the last 5,760 blocks of its chain,
and the node measured how old a block was from the headers it had received
from that peer so far, which arrive 2,000 at a time and can be far below the
peer's tip. It asked for blocks the peer no longer keeps. It now also uses the
height the peer announced when it connected, and downloads such blocks from
peers that keep the whole chain.

Mempool policy
--------------

- A transaction that creates an ML-DSA-44 (witness v2) output is not relayed
  or mined by default while that deployment is not active for the next block
  (`pq-output-before-activation`). Until then such an output has no spending
  rule and any miner could take it. The wallet already refused to create one;
  the mempool accepted one from any other source. Blocks holding one stay
  valid. On a reorganization back to before activation, such transactions
  leave the mempool. The deployment is not scheduled on mainnet.
- The dust limit of an ML-DSA-44 output allows for the size of its spend, a
  signature and public key of 975 vbytes, where it used that of a P2WPKH spend.
  At the default rate it is 3,054 avianshis, not 294.

Other fixes from Bitcoin Core
-----------------------------

Six from 30.3, one from 31.0 and one from 32.0:

- A block submitted through the mining interface with a coinbase of the
  miner's own has its witness commitment checked. The result of the check on
  the template's coinbase was kept, so the node could take a block for its
  tip that every other node refuses. The Stratum v2 provider made the check
  itself; a client of the IPC interface was not covered. (#33745)
- Interrupting a `-reindex` right at its start no longer leaves a process
  that does not exit. (#35652)
- In block validation, the data the script checks work on is kept until the
  checks have finished, whichever way the function is left. Bitcoin Core
  names the earlier order as the root cause of CVE-2024-52911. (#35209)
- `bumpfee`, `psbtbumpfee` and the GUI report an error where they crashed,
  when the unconfirmed inputs of the transaction depend on a very large
  cluster of unconfirmed transactions. (#34870)
- `removeprunedfunds` no longer makes the wallet forget what conflicting
  transactions spend, after which it could build a double spend. (#34358)
- The fee of a transaction with an input chosen from outside the wallet
  allows for the full size of that input's signature. (#35228)
- Two corrections with no known effect in use: a bounds check in the PSBT
  code (#34272) and an amount held as a boolean in coin selection (#34888).

Asset database
--------------

- A rebuild of the asset database writes the undo records of reissues, as a
  synced node has them. A database rebuilt from nothing had none, so when a
  block with a reissue was reorganized out, the units, IPFS hash, ANS id and
  verifier string the reissue had set stayed in place, and the node could go on
  to judge later transactions of that asset differently from the network.
- A block is not disconnected when its reissue undo record is there and cannot
  be read. The read result was ignored and the block was disconnected without
  it. 4.x fails the disconnect.
- The database records whether the address balances were kept (`-assetindex`).
  A node that had run with `-assetindex=0` and was started with the option on
  again served the balances it had last written, and could not disconnect a
  block that moved an asset it had no balance for, which stops a
  reorganization, and `listaddressesfortag` answered from the tags as they were.
  The balances are now read again from the UTXO set at that start, and the
  addresses of each tag from the tags of each address. This takes no block
  data, so it works on a pruned node. A database written by an earlier release
  carries no record and is taken to match the setting in use, and a run of an
  earlier release does not update the record: if the option was turned off and
  on again under an earlier release, start once with `-reindexassets`. A pruned
  node cannot use that option; there, start once with `-assetindex=0` and then
  with it on.

- The start-up waits for a rebuild of the asset database to finish before the
  node starts and the GUI opens its window. It went on while the rebuild ran:
  depending on which thread got there first, the window opened and the network
  threads started on a database half rebuilt, or the start-up waited and then
  went on although the rebuild had been interrupted. Pressing `q` on the
  splash screen during a rebuild then left a program that would not stop on
  Linux and crashed on Windows. It now shuts down, and the next start rebuilds
  again.

Proof-of-work cache
-------------------

- `powcache.dat` ends in a checksum, and a file that fails it is ignored. The
  file holds the hash each block header is known by. With a damaged entry the
  block it belongs to no longer matched its own index entry when read from
  disk, so it could not be served, rescanned or reorganized until the file was
  deleted. A file written by an earlier release has no checksum and is still
  read, once; the node writes the new format at shutdown.

- A block read from disk through its index entry takes its hash from that
  entry when the header on disk equals the header the entry holds, instead of
  computing the proof-of-work hash. A rescan, `-reindexassets`,
  `-reindex-chainstate`, `verifychain` and the building of an index are no
  slower when `powcache.dat` is missing or was ignored. The file still saves
  that work on a `-reindex`, which has no index to read through.

- `generatetoaddress`, `generatetodescriptor` and `generateblock` no longer
  put the hash of every nonce they try into the cache. A few hundred blocks
  mined on regtest left a million entries, 64 MB, to be written at shutdown
  and read at the next start.

The first block after a start
-----------------------------

- The first block a node connected after each start took about 20 seconds
  on mainnet, and most of the node waited for it: RPC calls that need the
  chain, other blocks and transactions, and the window of the GUI, which
  stopped responding, usually while "Loading wallets…" was up. The
  check for version bits that this release does not know walked the whole
  chain, once for each bit, with the validation and mempool locks held. It
  now begins at the height up to which this release knows every rule
  (`MinBIP9WarningHeight`, block 5456000 on mainnet), and it passes over the
  bits that say which proof-of-work algorithm a block has, which are not
  version bits on Avian. A period in which more than nine blocks in ten were
  MinotaurX blocks would have raised "Unknown new rules activated
  (versionbit 16)".

Wallet
------

- The wallet does not pay to a Taproot (witness v1) or ML-DSA-44 (witness v2)
  address, or send change to one it is given, while that deployment is not
  active. Such an output has no spending rule yet, so any miner could take it.
  No Avian wallet hands out these addresses on mainnet, where neither is
  scheduled; the check covers one pasted from elsewhere. It applies to the
  send RPCs, `sendall`, `fundrawtransaction`, `walletcreatefundedpsbt` and the
  GUI. A transaction built by hand with `createrawtransaction` is not checked.
- An asset transaction the mempool refuses is reported as refused, with the
  reason, and is not kept. The wallet used to record it and report success, in
  the GUI and in the asset RPCs, and its inputs then counted as spent until the
  transaction was abandoned. 4.x reported the refusal.
- `sendall` leaves asset coins alone when it chooses the coins itself. It
  collected them with the AVN coins, and unless `send_max` happened to drop
  them, the transaction it built was invalid for a wallet holding an asset.
- Part of a restricted asset can be transferred. The rest comes back as
  change, and the change went to a new address without the tags the asset
  requires, so the node refused the transaction. It now returns to an address
  the asset is spent from that passes the verifier string, as in 4.x. A change
  address that is named and lacks the tags is refused with a message saying
  so. This applies to `transfer` and the Transfer Assets page.
- The wallet does not choose a coin of a restricted asset that lies at an
  address frozen for the asset, as long as it has others. Such a coin cannot
  be spent, and the transfer was refused although the wallet held enough at
  addresses that are not frozen. 4.x left these coins out.
- The change of an asset transaction goes to a change address of the wallet:
  the AVN change of an issue, a reissue and a transfer, and the asset change of
  a transfer. It went to a new receiving address each time. These filled the
  list of receiving addresses, and the transaction list showed the change of
  an issue as a payment to oneself of nearly the whole amount spent, with a
  receipt beside it.
- `transferfromaddress` and `transferfromaddresses` refuse an asset change
  address that is not a legacy (P2PKH) address, as `transfer` does.
- The asset RPCs that use the wallet, and `distributereward`, wait until the
  wallet has processed the chain tip, as the other wallet RPCs do. Called
  straight after a block they worked from the wallet as it was before that
  block: `listmyassets` showed the earlier balance. Only `consolidateutxos`
  waited.

PSBT
----

Partially signed transactions are new in 5.x, and three places still expected
signatures without `SIGHASH_FORKID`, which every Avian signature carries:

- A PSBT holding a partial signature could not be decoded ("Signature is not a
  valid encoding"), so a multisig could not be signed by passing a PSBT from
  one signer to the next. The reverse now holds: a partial signature without
  `SIGHASH_FORKID`, which no Avian node accepts, is refused when the PSBT is
  decoded.
- A PSBT whose sighash field was set, as the GUI sets it when it signs, was
  refused by the next signer with "Specified sighash value does not match value
  stored in PSBT". The default type is now `ALL|FORKID`, in the GUI and in
  `walletprocesspsbt` and `descriptorprocesspsbt`, and is not written to the
  field.
- A fully signed PSBT was never reported complete: `walletprocesspsbt` answered
  `"complete": false` and gave no `hex`.

A PSBT input is no longer signed with `SIGHASH_SINGLE` when the transaction has
no output at that input's index. For a non-witness input that signature does
not commit to the transaction at all, and could be used to spend any other coin
of the same key. `signrawtransactionwithwallet` already leaves such an input
unsigned. The input stays unsigned and can be signed with another type; a
signature of that kind already in the PSBT is still finalized.

RPC
---

- The `asm` of a scriptSig names the hash type of an Avian signature:
  `<signature>[ALL|FORKID]` where it showed the type as a hex byte at the
  end of the signature, `<signature>41`. Every Avian signature carries
  `SIGHASH_FORKID`, and the names were not used for any type with it. This
  is the form Bitcoin Core uses for its own types. It applies to
  `decoderawtransaction`, `getrawtransaction` and `getblock` with verbose
  output, the REST interface, `decodepsbt` and `avian-tx -json`. The `hex`
  fields are unchanged.
- `generateblock` with a transaction that pays a fee builds a valid block.
  The founders were paid 5% of the subsidy alone, where the rules require 5%
  of the subsidy and the fees, so the block was refused with `bad-cb-payee`
  (on mainnet from height 1,121,001).
- `avian-cli -netinfo` works with Avian nodes. It required a server version
  of Bitcoin Core 0.21 or later, which no Avian version number reaches, and
  refused to run. It now requires Avian 5.0.0.
- `avian-cli issue` passes its ninth argument, `has_ans`, as a boolean. It was
  sent as a string, which the RPC refused.
- A block refused for failing a script check is reported as
  `block-script-verify-flag-failed` also when the failure is a rule of
  `SIGHASH_FORKID` (strict signature encoding) or of ML-DSA-44. Those two were
  reported with the label of a relay policy failure,
  `mempool-script-verify-flag-failed`. What is valid is unchanged.
- `help` lists `viewmytaggedaddresses` and `viewmyrestrictedaddresses` under
  "Restricted assets" with the other restricted asset RPCs, not under a heading
  of their own.

GUI
---

Fixes from a comparison of the asset pages, coin control and the PSBT dialog
with the 4.2.1 wallet:

- Each wallet's Create Assets, Manage Assets and Transfer Assets page has its
  own coin control. They shared one for the whole program, so with two wallets
  open, a custom change address set in one was used by the other without being
  shown there: its AVN change and the owner token it handed back went to that
  address.
- An owner token or a message channel token can be transferred again. The
  amount was filled in as 0.00000001 where the wallet requires 1, in a field
  that cannot be edited.
- A sub-qualifier can be issued from a parent qualifier coin that holds more
  than one. The transaction returned one of them and spent them all, and the
  node refused it. This also affected `issuequalifierasset`.
- Manage Assets offers a restricted asset (`$NAME`) for reissue to the wallet
  that holds the owner token `NAME!`, as 4.x did. It was missing from the list,
  which put the verifier string out of reach. A verifier string typed for one
  asset is dropped when another is selected, and the confirmation shows the
  string a reissue sets.
- A locked asset coin is not spent, in the GUI or by the asset RPCs, and the
  overview, `listmyassets` and `myansnames` leave it out as 4.x does. The asset
  coin control shows it as locked, where it can be unlocked. It was selected
  like any other. In the tree view of that dialog, a coin at an address that
  holds several can be selected again.
- The asset coin control forgets its selection once the transfer is sent. The
  coins it named were spent, and the next transfer failed on them.
- On Create Assets, the list of assets to issue under follows the asset type.
  After Sub Qualifier Asset had been selected the list held the wallet's
  qualifiers for every other type, or nothing in a wallet without one, so a
  sub-asset, unique asset or message channel could not be given its parent
  until Restricted Asset had been selected and left. The list is also read
  again when the page
  is opened, so an asset received since is there. It offers only qualifiers,
  not sub-qualifiers, for a sub-qualifier and only main assets for a
  restricted asset.
- On Create Assets, a qualifier name is given its leading `#` when it is typed
  without one, and the name shown beside the field no longer carries the
  parent picked for another type. A name typed for one type is checked again
  when the type is changed. An address field of the name system showed below
  the form with its box unticked; it is hidden.
- The amount of an asset is shown and entered with the decimals the asset has:
  `5` for an asset without decimals, `5.00` for one with two. The field took
  eight for every asset. An amount finer than the asset is divisible cannot be
  entered.
- The asset pages do not hold a lock of the wallet or the node while a message
  box waits for an answer. While the confirmation of a freeze or a tag, or the
  box that follows an issue, a reissue or a transfer, stayed open, the wallet
  could not take in a new block; while the result of a Check on the restricted
  assets page stayed open, the node could not connect one.
- A custom change address on Transfer Assets receives the change of the asset
  whether or not coins are selected; it did only with a selection. On Create,
  Manage and Transfer Assets it has to be a legacy (P2PKH) address, as it is
  given an asset output.
- The transaction list says what happened to an asset. An issue, a reissue, an
  asset sent and an asset received each have a row with the amount and the
  name of the asset, as in 4.x, and the type filter has an Assets entry. These
  outputs were listed as "Sent to" or "Received with" and 0.00 AVN. A transfer
  that pays no coins to anyone shows its fee in a row of its own. An asset
  sent to an address of the wallet has a row "Asset sent to yourself", with
  its fee beside it; change has no row. The balloon for a new transaction and
  the recent transactions on the Overview page show the asset and its amount.
- The details of a transaction say what each asset output does: an issue, a
  reissue, a transfer with its amount and address, a tag, a freeze, and which
  of them is change or an address of the wallet. They showed the coins only,
  so an asset transaction read as a debit and a credit of 0.00 AVN.
- The transaction list uses colour in both themes: an amount that leaves the
  wallet is red, a transaction that does not count yet is grey, an abandoned
  one is pale red. The themes gave every table cell one fixed colour.
- The Type column of the transaction list is wide enough for its longest
  entry. "Asset sent to" and "Transaction fee" were cut short. A column
  that was given a width by hand keeps it.
- Transfer Assets lists an asset received after the page was first opened. It
  kept the list of its first visit until the wallet was restarted.
- Create Assets, Manage Assets and the restricted assets page warn before a
  transaction is made while the wallet is still syncing, as Send and Transfer
  Assets do.
- The PSBT dialog asks before it signs with `NONE` or `SINGLE` and says what
  such a signature leaves open to whoever holds the transaction.
- Consolidate UTXOs leaves a locked coin alone. It listed and spent it like any
  other. It also leaves an unconfirmed coin for a later run: the coin one batch
  made could be taken up by the next, which chains large transactions until
  the mempool refuses them. A batch spends its own coins and no others, a coin
  too large for what is left of a batch is passed over for a smaller one, and
  the progress counts coins, since the number of batches depends on their
  amounts. A run that ends normally is reported as information and not as a
  warning. When the coins left are worth less than 0.001 AVN together the run
  ends; it used to go round until it was cancelled. The dialog does not run on
  a wallet without private keys. Cancel stops the run before the next batch;
  one more batch used to be sent first. A batch the node does not accept ends
  the run with a message saying so, where the run went on through the rest of
  the coins and reported success. Before it starts, the list is brought up to
  date with the settings, and the confirmation says how many UTXOs holding how
  much go to which address. A batch has at most 600 UTXOs: a transaction of
  more is not relayed.
- The name of a message channel keeps its lower-case letters on Create Assets.
  The part after the `~` may hold letters of either case, digits and `_`, up to
  twelve characters, and the page put all of it in capitals, so a channel such
  as `NAME~news` could only be issued with the `issue` RPC. `NAME~news` and
  `NAME~NEWS` are two different channels.
- An asset amount of ten billion or more can be entered on Transfer Assets.
- The asset pages and the Send page take the lock of the node only to look
  something up. Selecting an asset on Transfer Assets or Manage Assets, the
  availability check on Create Assets and the lookup of a `.AVN` name kept it
  while they updated the page, and took the lock of the wallet under it, the
  other way round from the rest of the program. Together with a block or a
  wallet RPC arriving at that moment this could stop the wallet for good.
- A new splash screen. It shows the Avian logomark as the brand guidelines
  give it, upright and unaltered, on the teal of the brand, and the progress
  of the start-up as a bar. On a test network it is white with the blue
  testnet eagle and the name of the network.
- The start-up says what it is doing after the block index has been read:
  "Preparing block index…" and "Checking block files…", each with a
  percentage, and "Loading chain state…". On a long chain these steps take
  some seconds, during which the splash screen stayed at "Loading blocks...
  100%".
- A new application icon, the white logomark upright on the teal of the
  brand, for the program, the Windows installer and the macOS bundle. On the
  test networks the icon is the blue one; it used to be the mainnet icon with
  its colours shifted.
- The PSBT dialog says what an asset output does: an issue with its units and
  reissuable flag, a reissue with what it changes, the name record either of
  them sets, the creation of an owner token, a tag added to or removed from an
  address, a freeze. All of these read "Transfers" or were left as an empty
  line. Its warning before broadcasting a transaction signed with
  `ANYONECANPAY` now appears; it looked only at partial signatures, which a
  signed input no longer has.
- A wallet with very many transactions no longer stops the window from
  responding while "Loading wallets…" is shown, nor for a moment with each new
  block. The transaction list composed a text for every comparison of its
  sort and looked up the label of every row in the address book, also when
  nothing was searched for; with some hundred thousand rows that took seconds.
- The "Restrict Addresses/Global" tab of the restricted assets page offers the
  restricted assets that exist. It listed every main asset the wallet
  administers with a `$` in front, whether or not a restricted asset of that
  name had been issued.

IPC
---

- With `-ipcbind=unix`, `avian-node` listens on `<datadir>/node.sock`, the
  path the option's help and `doc/design/multiprocess.md` give. It listened on
  `<datadir>/avian-node.sock`, so a client looking for the documented path did
  not find it. A client that was given the old path must be pointed at the new
  one.

Build
-----

- `avian-tx`, `avian-util` and `avian-wallet` build. They are off by default
  (`-DBUILD_TX=ON`, `-DBUILD_UTIL=ON`, `-DBUILD_WALLET_TOOL=ON`) and none of
  them linked when turned on. The warning of `avian-wallet dump` no longer
  speaks of Bitcoin.

Regtest
-------

- Regtest keeps a fixed difficulty, as Bitcoin's regtest does. The difficulty
  algorithm that regtest uses after the dual-algo switch ignored the setting,
  so blocks mined back to back grew harder until `generatetoaddress` returned
  fewer blocks than asked. 4.2.1 retargets on regtest, so a regtest chain
  shared with 4.2.1 nodes splits once they change the difficulty; nodes sharing
  a regtest chain should all run this release. Mainnet and the test networks
  are unchanged.
- Regtest has assumeutxo data for a snapshot at height 299, for the functional
  tests, and lists Bitcoin's never-resolving DNS seed so the tests can run the
  seed logic. Mainnet and the test networks have no assumeutxo data.

Chain parameters
----------------

The sync hints for mainnet are moved from block 5,412,000 to block 5,456,000:

- `defaultAssumeValid`:
  `000000001782ac3ccee3d5b0dbc74225f89636a1eafee5e3e782c2f8d4a61833`
- `nMinimumChainWork`:
  `00000000000000000000000000000000000000000000000046a85da2a0c8ea9c`
- `chainTxData`: 6,195,580 transactions as of 7 December 2026
- `MinBIP9WarningHeight`: 5,456,000, with the assumed-valid block

A new node skips script verification for the blocks up to that height, so its
first sync is faster.

Credits
=======

Thanks to everyone who directly contributed to this release.

