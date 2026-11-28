// Copyright (c) 2011-2015 The Bitcoin Core developers
// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_SENDASSETSENTRY_H
#define BITCOIN_QT_SENDASSETSENTRY_H

#include <qt/walletmodel.h>
#include <qt/sendcoinsrecipient.h>

#include <QStackedWidget>

class WalletModel;
class PlatformStyle;
namespace wallet {
class CCoinControl;
} // namespace wallet
class QStringListModel;
class QSortFilterProxyModel;
class QCompleter;

namespace Ui {
    class SendAssetsEntry;
}

/**
 * A single entry in the dialog for sending avians.
 * Stacked widget, with different UIs for payment requests
 * with a strong payee identity.
 */
class SendAssetsEntry : public QStackedWidget
{
    Q_OBJECT

public:
    explicit SendAssetsEntry(const wallet::CCoinControl& asset_control, const PlatformStyle *platformStyle, const QStringList myAssetsNames, QWidget *parent = nullptr);
    ~SendAssetsEntry();

    void setModel(WalletModel *model);
    bool validate();
    SendAssetsRecipient getValue();

    /** Return whether the entry is still empty and unedited */
    bool isClear();

    void setValue(const SendAssetsRecipient &value);
    void setAddress(const QString &address);
    void CheckOwnerBox();
    void IsAssetControl(bool fIsAssetControl, bool fIsOwner);
    void setCurrentIndex(int index);

    /** Set up the tab chain manually, as Qt messes up the tab chain by default in some cases
     *  (issue https://bugreports.qt-project.org/browse/QTBUG-10907).
     */
    QWidget *setupTabChain(QWidget *prev);

    void setFocus();
    void setFocusAssetListBox();

    bool fUsingAssetControl;
    bool fShowAdministratorList;

    void refreshAssetList();
    //! Bring the list of assets up to date with the wallet and keep what is selected.
    void updateAssetNames(bool wait = true);
    void switchAdministratorList(bool fSwitchStatus = true);

    QStringListModel* stringModel;
    QSortFilterProxyModel* proxy;
    QCompleter* completer;

    bool eventFilter(QObject *object, QEvent *event) override;


public Q_SLOTS:
    void clear();

Q_SIGNALS:
    void removeEntry(SendAssetsEntry *entry);
    void payAmountChanged();
    void subtractFeeFromAmountChanged();

private Q_SLOTS:
    void deleteClicked();
    void on_payTo_textChanged(const QString &address);
    void on_addressBookButton_clicked();
    void on_pasteButton_clicked();
    void onAssetSelected(int index);
    void onSendOwnershipChanged();

private:
    SendAssetsRecipient recipient;
    Ui::SendAssetsEntry *ui;
    WalletModel *model;
    const PlatformStyle *platformStyle;
    //! The selection of the page this entry is on.
    const wallet::CCoinControl& m_asset_control;

    bool updateLabel(const QString &address);
};

#endif // BITCOIN_QT_SENDASSETSENTRY_H
