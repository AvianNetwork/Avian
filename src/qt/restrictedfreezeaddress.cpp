// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/restrictedfreezeaddress.h>
#include <qt/forms/ui_restrictedfreezeaddress.h>

#include <qt/assettablemodel.h>
#include <qt/clientmodel.h>
#include <qt/walletmodel.h>

#include <assets/assets.h>
#include <validation.h>

#include <string>
#include <vector>

#include <QTimer>

FreezeAddress::FreezeAddress(const PlatformStyle *_platformStyle, QWidget *parent) :
    QWidget(parent),
    ui(new Ui::FreezeAddress),
    platformStyle(_platformStyle)
{
    ui->setupUi(this);

    // Toggle change-address field when the checkbox is clicked
    connect(ui->checkBoxChangeAddress, &QCheckBox::toggled,
            ui->lineEditChangeAddress, &QLineEdit::setEnabled);
}

FreezeAddress::~FreezeAddress()
{
    delete ui;
}

void FreezeAddress::setWalletModel(WalletModel *_model)
{
    this->model = _model;
    if (!_model)
        return;

    AssetTableModel *assetModel = _model->getAssetTableModel();
    connect(assetModel, &QAbstractItemModel::dataChanged,   this, &FreezeAddress::populateAssetComboBox);
    connect(assetModel, &QAbstractItemModel::layoutChanged, this, &FreezeAddress::populateAssetComboBox);
    connect(assetModel, &QAbstractItemModel::rowsInserted,  this, &FreezeAddress::populateAssetComboBox);
    connect(assetModel, &QAbstractItemModel::rowsRemoved,   this, &FreezeAddress::populateAssetComboBox);
    // A restricted asset issued to an address outside the wallet changes no balance here,
    // so the list is also read again with each new block
    connect(&_model->clientModel(), &ClientModel::numBlocksChanged, this, &FreezeAddress::populateAssetComboBox);

    populateAssetComboBox();
}

void FreezeAddress::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    populateAssetComboBox();
}

void FreezeAddress::populateAssetComboBox()
{
    // The list is looked up in the asset database. The asset model reports a change from
    // inside the balance poll, so a tab that is not shown waits until it is.
    if (!model || !isVisible())
        return;

    // A freeze is signed with the owner token of the main asset: the candidates are the
    // restricted assets of the main assets this wallet administers
    AssetTableModel *assetModel = model->getAssetTableModel();
    std::vector<std::string> candidates;
    for (int row = 0; row < assetModel->rowCount(QModelIndex()); ++row) {
        QModelIndex idx = assetModel->index(row, AssetTableModel::Name);
        if (!assetModel->data(idx, AssetTableModel::AdministratorRole).toBool())
            continue;

        QString name = assetModel->data(idx, AssetTableModel::AssetNameRole).toString();

        // AssetTableModel has two cases for admin assets:
        //   1. Wallet holds both "FOO" and "FOO!" → row shows "FOO"  (AdministratorRole=true, FOO! skipped)
        //   2. Wallet holds only "FOO!"           → row shows "FOO!" (AdministratorRole=true)
        QString baseName = name.endsWith('!') ? name.chopped(1) : name;

        // Only root assets own restricted assets; skip sub-assets, qualifiers, and restricted entries
        if (baseName.contains('/') || baseName.startsWith('#') || baseName.startsWith('$'))
            continue;

        candidates.push_back("$" + baseName.toStdString());
    }

    // Most main assets have no restricted asset. cs_main for the lookups only, not while
    // the box is filled, and never waited for: while validation holds it, try again shortly.
    QStringList names;
    if (!candidates.empty()) {
        TRY_LOCK(cs_main, locked);
        if (!locked) {
            if (!m_retry_pending) {
                m_retry_pending = true;
                QTimer::singleShot(500, this, [this] {
                    m_retry_pending = false;
                    populateAssetComboBox();
                });
            }
            return;
        }
        if (CAssetsCache* cache{GetCurrentAssetCache()}) {
            for (const std::string& candidate : candidates) {
                CNewAsset asset;
                if (cache->GetAssetMetaDataIfExists(candidate, asset)) names << QString::fromStdString(candidate);
            }
        }
    }

    QStringList listed;
    for (int i = 0; i < ui->assetComboBox->count(); ++i) listed << ui->assetComboBox->itemText(i);
    if (names == listed)
        return;

    QString current = ui->assetComboBox->currentText();
    ui->assetComboBox->clear();
    ui->assetComboBox->addItems(names);

    // Restore previous selection if it is still present
    int idx = ui->assetComboBox->findText(current);
    if (idx >= 0)
        ui->assetComboBox->setCurrentIndex(idx);
}

void FreezeAddress::clear()
{
}
