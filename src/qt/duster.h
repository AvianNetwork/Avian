// Copyright (c) 2022 The Avian Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_DUSTER_H
#define BITCOIN_QT_DUSTER_H

#include <consensus/amount.h>
#include <primitives/transaction.h>

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>

#include <utility>
#include <vector>

namespace Ui
{
class DusterDialog;
}

class COutPoint;
class WalletModel;
class PlatformStyle;

namespace interfaces {
struct WalletTxOut;
}

namespace wallet {
class CCoinControl;
}

class DusterDialog : public QDialog
{
    Q_OBJECT

public:
    DusterDialog(const PlatformStyle*, QWidget* parent = nullptr);
    ~DusterDialog();
    void setModel(WalletModel* model);

private Q_SLOTS:
    void updateBlockList();
    void compactBlocks();
    void on_addressBookButton_clicked();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    Ui::DusterDialog* ui;
    const PlatformStyle* platformStyle;
    QTableWidget* blocksTable;
    WalletModel* model;
    int sortColumn;
    Qt::SortOrder sortOrder;
    QLabel* infoLabel;
    int blockDivisor;
    int minimumBlockAmount;
    enum {
        COLUMN_ADDRESS,       // 0 - Address
        COLUMN_AMOUNT,        // 1 - Amount
        COLUMN_CONFIRMATIONS, // 2 - Confirmations
        COLUMN_DATE,          // 3 - Date
        COLUMN_TXHASH,        // 4 - Details (Transaction Hash)
        COLUMN_LABEL,         // 5 - Label (hidden column for internal use)
        COLUMN_AMOUNT_INT64,  // 6 - Amount as int64 (hidden column for sorting)
        COLUMN_VOUT_INDEX,    // 7 - Vout index (hidden column)
        COLUMN_INPUT_SIZE     // 8 - Input size (hidden column)
    };

    void createBlockList();
    //! Whether the settings take a coin: within the input amounts, confirmed and not locked.
    bool takesCoin(const COutPoint& output, const interfaces::WalletTxOut& out) const;
    //! The coins of the wallet the settings take, as the wallet has them now.
    std::vector<std::pair<COutPoint, CAmount>> candidateCoins() const;
    void sortView(int column, Qt::SortOrder order);
    QString strPad(QString s, int nPadLength, QString sPadding);
};

#endif // BITCOIN_QT_DUSTER_H
