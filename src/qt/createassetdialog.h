// Copyright (c) 2011-2014 The Bitcoin Core developers
// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_CREATEASSETDIALOG_H
#define BITCOIN_QT_CREATEASSETDIALOG_H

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

namespace Ui {
    class CreateAssetDialog;
}

QT_BEGIN_NAMESPACE
class QModelIndex;
class QStringListModel;
class QSortFilterProxyModel;
class QCompleter;
QT_END_NAMESPACE

/** Dialog showing transaction details. */
class CreateAssetDialog : public QDialog
{
Q_OBJECT

public:
    explicit CreateAssetDialog(const PlatformStyle *platformStyle, QWidget *parent = nullptr);
    ~CreateAssetDialog();

    void setClientModel(ClientModel *clientModel);
    void setModel(WalletModel *model);

    int type;
    QString format;


    void setupCoinControlFrame(const PlatformStyle *platformStyle);
    void setupAssetDataView(const PlatformStyle *platformStyle);
    void setupFeeControl(const PlatformStyle *platformStyle);

    //! Fill the list with the wallet's assets a new asset of the selected type can be issued under.
    //! Without wait, only if the wallet is free.
    void updateAssetList(bool wait = true);
    void restrictedAssetSelected();
    void restrictedAssetNotSelected();

    void clear();
    void selectTypeName(int type, QString name);

    QStringListModel* stringModel;
    QSortFilterProxyModel* proxy;
    QCompleter* completer;

private:
    Ui::CreateAssetDialog *ui;
    ClientModel *clientModel;
    WalletModel *model;
    bool fFeeMinimized;
    const PlatformStyle *platformStyle;

    bool checkedAvailablity = false;

    // ANS Asset is a UI-only type that maps to ROOT at the consensus level,
    // but enforces qty=1, units=0, reissuable=true, and auto-appends .AVN
    static constexpr int ANS_ASSET_TYPE_INDEX = 7;

    // AIP-0010: true when the asset being created is a sub-asset of a .AVN name
    // (i.e. the ANS type combo should show XADDR only instead of ADDR+PROFILE)
    bool m_ansSubMode = false;
    CAvianNameSystemID::Type currentANSType() const;
    void setANSSubMode(bool subMode);

    void toggleIPFSText();
    void toggleANSText();
    void setUpValues();
    void showMessage(QString string);
    void showValidMessage(QString string);
    void showInvalidVerifierStringMessage(QString string);
    void hideInvalidVerifierStringMessage();
    void hideMessage();
    void disableCreateButton();
    void enableCreateButton();
    void CheckFormState();
    void updatePresentedAssetName(QString name);
    //! Whether an asset of the selected type is named after one picked from the list.
    bool HasParentAsset() const;
    QString GetSpecialCharacter();
    QString GetAssetName();
    void UpdateAssetNameMaxSize();
    void UpdateAssetNameToUpper();
    void setUniqueSelected();
    void setQualifierSelected();
    void clearSelected();
    void setANSAssetSelected();
    int getBurnType() const;

    // CoinControl
    // Update the passed in CCoinControl with state from the GUI
    void updateCoinControlState(wallet::CCoinControl& ctrl);

    // Fee
    void updateFeeMinimizedLabel();
    void minimizeFeeSection(bool fMinimize);

    // Validation
    // Returns true if this is an IPFS-hash or TXID.
    bool checkIPFSHash(QString hash);

private Q_SLOTS:
    void ipfsStateChanged();
    void ansStateChanged();
    void checkAvailabilityClicked();
    void openIpfsBrowser();
    void onNameChanged(QString name);
    void onAddressNameChanged(QString address);
    void onAddressEditingFinished();
    void onIPFSHashChanged(QString hash);
    void onANSTypeChanged(int index);
    void onANSDataChanged(QString data);
    void onCreateAssetClicked();
    void onUnitChanged(int value);
    void onChangeAddressChanged(QString changeAddress);
    void onAssetTypeActivated(int index);
    void onAssetListActivated(int index);
    void onClearButtonClicked();
    void onVerifierStringChanged(QString verifier);

    //CoinControl
    void coinControlFeatureChanged(bool);
    void coinControlButtonClicked();
    void coinControlChangeChecked(int);
    void coinControlChangeEdited(const QString &);
    void coinControlClipboardQuantity();
    void coinControlClipboardAmount();
    void coinControlClipboardFee();
    void coinControlClipboardAfterFee();
    void coinControlClipboardBytes();
    void coinControlClipboardLowOutput();
    void coinControlClipboardChange();
    void coinControlUpdateLabels();

    //Fee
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
    void focusSubAsset(const QModelIndex& index);
    void focusUniqueAsset(const QModelIndex& index);

protected:
    bool eventFilter( QObject* sender, QEvent* event) override;
    void showEvent(QShowEvent* event) override;


Q_SIGNALS:
    // Fired when a message should be reported to the user
    void message(const QString &title, const QString &message, unsigned int style);

private:
    //! Coin control of this page. One per page, and so one per wallet: shared between
    //! wallets, the change address set for one was used by the other.
    std::unique_ptr<wallet::CCoinControl> m_coin_control;
};

#endif // BITCOIN_QT_CREATEASSETDIALOG_H
