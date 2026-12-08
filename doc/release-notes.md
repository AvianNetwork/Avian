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
  mainnet, 18769 on testnet and 28769 on testnet4, and moves with `-port`.
  Signet and regtest keep the P2P port plus one. A node that set `bind=` to
  get around this can drop it. A Tor setup that points an onion service at
  127.0.0.1:7896 by hand has to point it at 7894.

Credits
=======

Thanks to everyone who directly contributed to this release:

