(note: this is a temporary file, to be added-to by anybody, and moved to
release-notes/ at release time)

Avian Core version *version* is now available from:

  <https://github.com/AvianNetwork/Avian/releases>

This release includes the following changes since the last release:

Notable changes
===============

Network
-------

- A node that accepts incoming connections and runs the RPC server starts
  with the default ports. Its local Tor onion target was the P2P port plus
  one, as in Bitcoin Core, which on Avian is the RPC port: 127.0.0.1:7896 on
  mainnet. On Linux and macOS the node stopped with "Failed to listen on any
  port"; on Windows both bound the same port. This affected `aviand` without
  a `-bind` option, and `avian-qt` with `-server`. The onion target is now
  one below the P2P port on mainnet and the testnets: 127.0.0.1:7894 on
  mainnet, 18769 on testnet and 28769 on testnet4, and moves with `-port`. A
  `-port` that would put it on the RPC port puts it on the other side of the
  P2P port: `-port=7897` gives 7898.
  Signet and regtest keep the P2P port plus one. A node that set `bind=` to
  get around this can drop it. A Tor setup that points an onion service at
  127.0.0.1:7896 by hand has to point it at 7894.

GUI
---

- The wallet uses Inter, the Avian Network brand typeface, in place of
  Konnect, whose licence the project does not hold. The eighteen Konnect
  font files are no longer shipped. The navigation buttons use Inter
  Regular; they used Konnect ExtraLight.
- A transfer of an asset to an address of the wallet has one "Asset sent to
  yourself" row for each asset. When an earlier release sent the change of
  such a transfer to a receiving address, the change was a second row; the
  two cannot be told apart, so the row now shows the transfer and its change
  together.
- The "Restrict Addresses/Global" tab lists a restricted asset issued to an
  address outside the wallet at the next block. It was missing until the tab
  was shown again. Its lookups no longer wait while the node validates a
  block.
- The "Manage Assets" page lists an asset whose owner token the wallet
  receives, and a restricted asset issued under one, while the page is open.
  It read its list only when the page was shown, and showing it again cleared
  the asset picked.
- A wallet without private keys can make asset transactions as PSBTs. The
  Transfer, Create and Manage Assets pages failed with "Signing transaction
  failed"; they now build the transaction unsigned and offer only "Create
  Unsigned", which copies the PSBT and can save it, for a wallet that holds
  the keys to sign. The Create Assets page says so when such a wallet cannot
  give an address for the asset; it built an issuance to no address.
- The "Restricted Assets" tabs check the address before building anything: a
  qualifier the address already has, or does not have to remove, and a freeze
  or unfreeze that changes nothing, are refused with a plain message in place
  of the consensus error. They confirm in the same dialog as the other asset
  pages, with the fee and a "Create Unsigned" button for a PSBT, and a custom
  change address takes the asset change as well as the AVN change. Text in the
  "IPFS / Hash" field that is not an IPFS hash or a transaction id is
  refused; it was left out of the transaction without a word. "Check" refuses
  text that is not an address; it reported it as not tagged or not frozen.
  The wallet passphrase is asked for after these checks, and the address is
  cleared once a change is sent.
- The "Address List" of the "Restricted Assets" page shows the qualifiers
  assigned to or removed from the wallet's own addresses, and the restricted
  assets frozen or unfrozen for them, by whoever sent the change, dated from
  its block, as 4.x did. It showed only what this node's GUI had submitted,
  often for someone else's address and without a date; those entries are no
  longer shown. The wallet keeps the changes of each address and asset in its
  file and the list shows the latest. When a block is disconnected its change
  goes and the one before it shows again. For changes made before this
  release, `rescanblockchain` fills the list.

Assets
------

- ANS IDs work once ANS v2 (AIP-0009) activates by version bits signalling.
  The node checked the deployment without looking at the chain, which is right
  only when it is set always or never active. So a deployment that activated
  by signalling still refused ANS IDs in transactions, blocks, the asset RPCs
  and the GUI. A block is now checked against ANS v2's state at its parent,
  and everything else against the state for the next block. Mainnet (never
  active), testnet and testnet4 (always active) behave as before. On regtest
  ANS v2 is signalled and active from block 432.

Wallet
------

- A wallet rescan on a node with `-blockfilterindex` inspects every block. The
  fast variant taken from Bitcoin Core asked the block filters for the
  wallet's scripts, which an asset output does not match, so a block whose
  only output for the wallet was an asset was skipped: assets received while
  the wallet was not loaded, and assets a `rescanblockchain` or an imported
  descriptor should have found, were missing. On such a node, run
  `rescanblockchain` once to find them. Nodes without `-blockfilterindex`,
  the default, were not affected. A rescan no longer gets faster with the
  index, and the help of `rescanblockchain`, `importdescriptors` and
  `restorewallet` no longer says so.

Updated RPCs
------------

- `getblock` returns a `coinbase_tx` object at verbosity 1, 2 and 3, with the
  coinbase transaction's `version`, `locktime`, `sequence`, `coinbase` (the
  input script) and `witness`. A pool can read the height and its tag from
  the coinbase without asking for every transaction at verbosity 2. The REST
  `/rest/block/<hash>.json` reply has it too. (Bitcoin Core #34512)
- `viewmytaggedaddresses` and `viewmyrestrictedaddresses` are wallet RPCs and
  list what the chain recorded for the wallet's own addresses, as the
  "Address List" does, with the `Height` and `Txid` of each change. They read
  a node database that only the GUI wrote to; its directory,
  `indexes/assets/myrestricted` in the data directory, is no longer used and
  can be deleted. With more than one wallet loaded they need the wallet
  named, as other wallet RPCs do.
- The asset RPCs that sign and send (`issue`, `transfer`, `reissue`,
  `addtagtoaddress`, `freezeaddress`, `distributereward` and the rest), and
  `consolidateutxos`, refuse
  a wallet without private keys before building anything, with a message that
  says so. They failed with "Signing transaction failed" after taking new
  addresses from the wallet.

Logging
-------

- A new `mining` logging category, enabled with `-debug=mining`. The
  `CreateNewBlock(): block weight: ...` line, logged for every block template
  whatever the logging settings, is now logged only in this category. A pool
  or Stratum v2 template provider builds templates often, so the line filled
  the log. (Bitcoin Core #36336)
- `-reindex` logs how far it has got: "Reindexing block file blk00042.dat
  (12% complete)...". (Bitcoin Core #33353)

Credits
=======

Thanks to everyone who directly contributed to this release:

