// Copyright (c) 2011-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/transactionrecord.h>

#include <assets/assets.h>
#include <assets/assettypes.h>
#include <chain.h>
#include <interfaces/wallet.h>
#include <key_io.h>

#include <algorithm>
#include <cstdint>

#include <QDateTime>

/* Return positive answer if transaction should be shown in list.
 */
bool TransactionRecord::showTransaction()
{
    // There are currently no cases where we hide transactions, but
    // we may want to use this in the future for things like RBF.
    return true;
}

/*
 * Decompose CWallet transaction to model transaction records.
 */
QList<TransactionRecord> TransactionRecord::decomposeTransaction(const interfaces::WalletTx& wtx)
{
    QList<TransactionRecord> parts;
    int64_t nTime = wtx.time;
    CAmount nCredit = wtx.credit;
    CAmount nDebit = wtx.debit;
    CAmount nNet = nCredit - nDebit;
    Txid hash = wtx.tx->GetHash();
    std::map<std::string, std::string> mapValue = wtx.value_map;

    bool all_from_me = true;
    bool any_from_me = false;
    if (wtx.is_coinbase) {
        all_from_me = false;
    } else {
        for (const bool mine : wtx.txin_is_mine)
        {
            all_from_me = all_from_me && mine;
            if (mine) any_from_me = true;
        }
    }

    if (all_from_me || !any_from_me) {
        CAmount nTxFee = nDebit - wtx.tx->GetValueOut();
        bool has_asset_output{false};
        // What else the transaction does with an asset, and its transfers to addresses of
        // this wallet that are not change
        bool has_asset_row{false};
        bool has_null_asset_output{false};
        QList<TransactionRecord> to_self;

        for(unsigned int i = 0; i < wtx.tx->vout.size(); i++)
        {
            const CTxOut& txout = wtx.tx->vout[i];
            const bool mine = wtx.txout_is_mine[i];
            CAssetOutputEntry asset;
            const bool is_asset{txout.scriptPubKey.IsAssetScript() && GetAssetData(txout.scriptPubKey, asset)};
            if (is_asset) has_asset_output = true;
            if (txout.scriptPubKey.IsNullAsset()) has_null_asset_output = true;

            if (all_from_me) {
                // Change is only really possible if we're the sender
                // Otherwise, someone just sent bitcoins to a change address, which should be shown
                if (wtx.txout_is_change[i]) {
                    continue;
                }

                if (is_asset) {
                    // An asset that leaves the wallet. One that stays is not a payment: the
                    // owner token handed back, the asset just issued (shown as a credit below).
                    if (!mine) {
                        TransactionRecord sub(hash, nTime);
                        sub.idx = i;
                        sub.type = TransactionRecord::TransferTo;
                        sub.address = EncodeDestination(asset.destination);
                        sub.assetName = asset.assetName;
                        sub.assetAmount = -asset.nAmount;
                        has_asset_row = true;
                        parts.append(sub);
                    }
                } else {
                //
                // Debit
                //

                TransactionRecord sub(hash, nTime);
                sub.idx = i;

                if (!std::get_if<CNoDestination>(&wtx.txout_address[i]))
                {
                    // Sent to Bitcoin Address
                    sub.type = TransactionRecord::SendToAddress;
                    sub.address = EncodeDestination(wtx.txout_address[i]);
                }
                else
                {
                    // Sent to IP, or other non-address transaction like OP_EVAL
                    sub.type = TransactionRecord::SendToOther;
                    sub.address = mapValue["to"];
                }

                CAmount nValue = txout.nValue;
                /* Add fee to first output */
                if (nTxFee > 0)
                {
                    nValue += nTxFee;
                    nTxFee = 0;
                }
                sub.debit = -nValue;

                parts.append(sub);
                }
            }

            if (mine && is_asset) {
                TransactionRecord sub(hash, nTime);
                sub.idx = i;
                sub.address = EncodeDestination(asset.destination);
                sub.assetName = asset.assetName;
                sub.assetAmount = asset.nAmount;
                if (all_from_me && asset.type == TX_TRANSFER_ASSET) {
                    // Nothing comes in or goes out. Whether it is a row is decided below.
                    sub.type = TransactionRecord::TransferToSelf;
                    to_self.append(sub);
                    continue;
                }
                sub.type = asset.type == TX_NEW_ASSET ? TransactionRecord::Issue :
                           asset.type == TX_REISSUE_ASSET ? TransactionRecord::Reissue :
                           TransactionRecord::TransferFrom;
                has_asset_row = true;
                parts.append(sub);
                continue;
            }

            if(mine)
            {
                //
                // Credit
                //

                TransactionRecord sub(hash, nTime);
                sub.idx = i; // vout index
                sub.credit = txout.nValue;
                if (wtx.txout_address_is_mine[i])
                {
                    // Received by Bitcoin Address
                    sub.type = TransactionRecord::RecvWithAddress;
                    sub.address = EncodeDestination(wtx.txout_address[i]);
                }
                else
                {
                    // Received by IP connection (deprecated features), or a multisignature or other non-simple transaction
                    sub.type = TransactionRecord::RecvFromOther;
                    sub.address = mapValue["from"];
                }
                if (wtx.is_coinbase)
                {
                    // Generated
                    sub.type = TransactionRecord::Generated;
                }

                parts.append(sub);
            }
        }

        // A transfer to an address of one's own is a row when it is all the transaction does
        // with an asset. Beside an issue, a reissue, a tag, a freeze or a transfer to someone
        // else it is a token handed back or change, which earlier releases sent to a receiving
        // address of the wallet. Such change, in a transaction from an earlier release, cannot be
        // told from the transfer itself, so each asset has one row with what stayed in the wallet.
        if (!has_asset_row && !has_null_asset_output) {
            QList<TransactionRecord> merged;
            for (const TransactionRecord& sub : to_self) {
                auto same = std::find_if(merged.begin(), merged.end(),
                                         [&](const TransactionRecord& m) { return m.assetName == sub.assetName; });
                if (same == merged.end()) {
                    merged.append(sub);
                } else {
                    same->assetAmount += sub.assetAmount;
                }
            }
            parts.append(merged);
        }

        // An asset transaction may pay coins to nobody, and then no row has taken the fee
        if (all_from_me && has_asset_output && nTxFee > 0) {
            parts.append(TransactionRecord(hash, nTime, TransactionRecord::Fee, "", -nTxFee, 0));
        }
    } else {
        //
        // Mixed debit transaction, can't break down payees
        //
        parts.append(TransactionRecord(hash, nTime, TransactionRecord::Other, "", nNet, 0));
    }

    return parts;
}

void TransactionRecord::updateStatus(const interfaces::WalletTxStatus& wtx, const uint256& block_hash, int numBlocks, int64_t block_time)
{
    // Determine transaction status

    // Sort order, unrecorded transactions sort to the top
    int typesort;
    switch (type) {
    case SendToAddress: case SendToOther:
        typesort = 2; break;
    case RecvWithAddress: case RecvFromOther:
        typesort = 3; break;
    default:
        typesort = 9;
    }
    status.sortKey = strprintf("%010d-%01d-%010u-%03d-%d",
        wtx.block_height,
        wtx.is_coinbase ? 1 : 0,
        wtx.time_received,
        idx,
        typesort);
    status.countsForBalance = wtx.is_trusted && !(wtx.blocks_to_maturity > 0);
    status.depth = wtx.depth_in_main_chain;
    status.m_cur_block_hash = block_hash;

    // For generated transactions, determine maturity
    if (type == TransactionRecord::Generated) {
        if (wtx.blocks_to_maturity > 0)
        {
            status.status = TransactionStatus::Immature;

            if (wtx.is_in_main_chain)
            {
                status.matures_in = wtx.blocks_to_maturity;
            }
            else
            {
                status.status = TransactionStatus::NotAccepted;
            }
        }
        else
        {
            status.status = TransactionStatus::Confirmed;
        }
    }
    else
    {
        if (status.depth < 0)
        {
            status.status = TransactionStatus::Conflicted;
        }
        else if (status.depth == 0)
        {
            status.status = TransactionStatus::Unconfirmed;
            if (wtx.is_abandoned)
                status.status = TransactionStatus::Abandoned;
        }
        else if (status.depth < RecommendedNumConfirmations)
        {
            status.status = TransactionStatus::Confirming;
        }
        else
        {
            status.status = TransactionStatus::Confirmed;
        }
    }
    status.needsUpdate = false;
}

bool TransactionRecord::statusUpdateNeeded(const uint256& block_hash) const
{
    assert(!block_hash.IsNull());
    return status.m_cur_block_hash != block_hash || status.needsUpdate;
}

QString TransactionRecord::getTxHash() const
{
    return QString::fromStdString(hash.ToString());
}

int TransactionRecord::getOutputIndex() const
{
    return idx;
}
