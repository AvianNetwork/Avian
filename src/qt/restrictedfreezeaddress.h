// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_RESTRICTEDFREEZEADDRESS_H
#define BITCOIN_QT_RESTRICTEDFREEZEADDRESS_H

#include <QWidget>

class PlatformStyle;
class WalletModel;

namespace Ui {
    class FreezeAddress;
}

class FreezeAddress : public QWidget
{
    Q_OBJECT
public:
    explicit FreezeAddress(const PlatformStyle *platformStyle, QWidget *parent = nullptr);
    ~FreezeAddress();

    void setWalletModel(WalletModel *model);
    Ui::FreezeAddress *getUI() { return ui; }
    void clear();

protected:
    void showEvent(QShowEvent* event) override;

private Q_SLOTS:
    void populateAssetComboBox();

private:
    Ui::FreezeAddress *ui;
    WalletModel *model{nullptr};
    //! A lookup that found cs_main taken is waiting to run again
    bool m_retry_pending{false};
    const PlatformStyle *platformStyle;
};

#endif // BITCOIN_QT_RESTRICTEDFREEZEADDRESS_H
