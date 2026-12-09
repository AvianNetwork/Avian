// Copyright (c) 2011-2014 The Bitcoin Core developers
// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_REISSUEASSETDIALOG_H
#define BITCOIN_QT_REISSUEASSETDIALOG_H

#include <qt/walletmodel.h>
#include <assets/ans.h>

#include <QDialog>

#include <memory>

class PlatformStyle;
namespace wallet {
class CCoinControl;
} // namespace wallet
class WalletModel;
class ClientModel;
class CNewAsset;
class QStringListModel;
class QSortFilterProxyModel;
class QCompleter;

namespace Ui
{
class ReissueAssetDialog;
}

QT_BEGIN_NAMESPACE
class QModelIndex;
QT_END_NAMESPACE

/** Dialog showing transaction details. */
class ReissueAssetDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ReissueAssetDialog(const PlatformStyle* platformStyle, QWidget* parent = nullptr);
    ~ReissueAssetDialog();

    void setClientModel(ClientModel* clientModel);
    void setModel(WalletModel* model);

    QString formatGreen;
    QString formatBlack;

    void setupCoinControlFrame(const PlatformStyle* platformStyle);
    void setupAssetDataView(const PlatformStyle* platformStyle);
    void setupFeeControl(const PlatformStyle* platformStyle);
    void updateAssetsList();
    void updateAssetsListAsync();

    void clear();

    QStringListModel* stringModel;
    QSortFilterProxyModel* proxy;
    QCompleter* completer;

private:
    Ui::ReissueAssetDialog* ui;
    ClientModel* clientModel;
    WalletModel* model;
    const PlatformStyle* platformStyle;
    bool fFeeMinimized;

    CNewAsset* asset;
    QString m_pendingAssetName; // asset to select once the async combo list finishes loading
    bool m_list_loading{false}; // a read of the asset list is running
    bool m_list_reload{false};  // and another was asked for meanwhile

    // AIP-0010: true when the asset being reissued is a sub-asset of a .AVN name
    bool m_ansSubMode = false;
    CAvianNameSystemID::Type currentANSType() const;
    void setANSSubMode(bool subMode);

    void toggleIPFSText();
    void toggleANSText();
    void setUpValues();
    void showMessage(QString string);
    void showValidMessage(QString string);
    void hideMessage();
    void disableReissueButton();
    void enableReissueButton();
    void CheckFormState();
    void disableAll();
    void enableDataEntry();
    void buildUpdatedData();
    void setDisplayedDataToNone();

    // CoinControl
    //  Update the passed in CCoinControl with state from the GUI
    void updateCoinControlState(wallet::CCoinControl& ctrl);

    // Fee
    void updateFeeMinimizedLabel();
    void minimizeFeeSection(bool fMinimize);

    // Validation of IPFS
    bool checkIPFSHash(QString hash);

    void restrictedAssetSelected();
    void restrictedAssetUnselected();

    void showInvalidVerifierStringMessage(QString string);
    void hideInvalidVerifierStringMessage();

protected:
    bool eventFilter(QObject* sender, QEvent* event) override;

private Q_SLOTS:
    void onAssetSelected(int index);
    void onQuantityChanged(double qty);
    void onIPFSStateChanged();
    void onANSStateChanged();
    void onIPFSHashChanged(QString hash);
    void onANSDataChanged(QString data);
    void onANSTypeChanged(int index);
    void onAddressNameChanged(QString address);
    void onAddressEditingFinished();
    void onReissueAssetClicked();
    void onReissueBoxChanged();
    void onUnitChanged(int value);
    void onClearButtonClicked();
    void onVerifierStringChanged(QString verifier);
    void openIpfsBrowser();

    // CoinControl
    void coinControlFeatureChanged(bool);
    void coinControlButtonClicked();
    void coinControlChangeChecked(int);
    void coinControlChangeEdited(const QString&);
    void coinControlClipboardQuantity();
    void coinControlClipboardAmount();
    void coinControlClipboardFee();
    void coinControlClipboardAfterFee();
    void coinControlClipboardBytes();
    void coinControlClipboardLowOutput();
    void coinControlClipboardChange();
    void coinControlUpdateLabels();

    // Fee
    void on_buttonChooseFee_clicked();
    void on_buttonMinimizeFee_clicked();
    void setMinimumFee();
    void updateFeeSectionControls();
    void updateMinFeeLabel();
    void updateSmartFeeLabel();
    void feeControlFeatureChanged(bool);

    void setBalance(const interfaces::WalletBalances& balances);
    void updateDisplayUnit();

public Q_SLOTS:
    void focusReissueAsset(const QModelIndex& index);

Q_SIGNALS:
    // Fired when a message should be reported to the user
    void message(const QString& title, const QString& message, unsigned int style);

private Q_SLOTS:
    void onAssetsListLoaded(QStringList assetsList);

private:
    //! Coin control of this page. One per page, and so one per wallet: shared between
    //! wallets, the change address set for one was used by the other.
    std::unique_ptr<wallet::CCoinControl> m_coin_control;
};

#endif // BITCOIN_QT_REISSUEASSETDIALOG_H
