// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/restrictedassetsdialog.h>
#include <qt/forms/ui_restrictedassetsdialog.h>

#include <qt/bitcoinunits.h>
#include <qt/clientmodel.h>
#include <interfaces/node.h>
#include <qt/guiutil.h>
#include <qt/optionsmodel.h>
#include <qt/platformstyle.h>
#include <qt/walletmodel.h>
#include <qt/assettablemodel.h>
#include <qt/assetfilterproxy.h>

#include <assets/assets.h>
#include <assets/assettypes.h>
#include <addresstype.h>
#include <key_io.h>
#include <validation.h>
#include <qt/guiconstants.h>
#include <qt/restrictedassignqualifier.h>
#include <qt/forms/ui_restrictedassignqualifier.h>
#include <qt/restrictedfreezeaddress.h>
#include <qt/forms/ui_restrictedfreezeaddress.h>
#include <qt/sendcoinsdialog.h>
#include <qt/myrestrictedassettablemodel.h>
#include <wallet/asset_tx.h>
#include <wallet/wallet.h>

#include <QGraphicsDropShadowEffect>
#include <QDateTime>
#include <QFontMetrics>
#include <QMessageBox>
#include <QScrollBar>
#include <QSettings>
#include <QTextDocument>
#include <QTimer>
#include <QSortFilterProxyModel>

#include <policy/policy.h>
#include <core_io.h>
#include <psbt.h>
#include <streams.h>
#include <util/strencodings.h>

#include <fstream>
#include <wallet/coincontrol.h>

RestrictedAssetsDialog::RestrictedAssetsDialog(const PlatformStyle *_platformStyle, QWidget *parent) :
        QDialog(parent),
        ui(new Ui::RestrictedAssetsDialog),
        clientModel(0),
        model(0),
        platformStyle(_platformStyle)
{
    ui->setupUi(this);
    setWindowTitle("Manage Restricted Assets");
    setupStyling(_platformStyle);
}

void RestrictedAssetsDialog::setClientModel(ClientModel *_clientModel)
{
    this->clientModel = _clientModel;
}

void RestrictedAssetsDialog::setModel(WalletModel *_model)
{
    this->model = _model;

    if(_model && _model->getOptionsModel()) {
        setBalance(_model->getCachedBalance());
        connect(_model, &WalletModel::balanceChanged, this, &RestrictedAssetsDialog::setBalance);
        connect(_model->getOptionsModel(), &OptionsModel::displayUnitChanged, this, &RestrictedAssetsDialog::updateDisplayUnit);
        updateDisplayUnit();

        assetFilterProxy = new AssetFilterProxy(this);
        assetFilterProxy->setSourceModel(_model->getAssetTableModel());
        assetFilterProxy->setDynamicSortFilter(true);
        assetFilterProxy->setAssetNamePrefix("$");
        assetFilterProxy->setSortCaseSensitivity(Qt::CaseInsensitive);
        assetFilterProxy->setFilterCaseSensitivity(Qt::CaseInsensitive);

        myRestrictedAssetsFilterProxy = new QSortFilterProxyModel(this);
        myRestrictedAssetsFilterProxy->setSourceModel(_model->getMyRestrictedAssetsTableModel());
        myRestrictedAssetsFilterProxy->setDynamicSortFilter(true);
        myRestrictedAssetsFilterProxy->setSortCaseSensitivity(Qt::CaseInsensitive);
        myRestrictedAssetsFilterProxy->setFilterCaseSensitivity(Qt::CaseInsensitive);

        myRestrictedAssetsFilterProxy->setSortRole(Qt::EditRole);

        ui->myAddressList->setModel(myRestrictedAssetsFilterProxy);
        ui->myAddressList->horizontalHeader()->setStretchLastSection(true);
        ui->myAddressList->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        ui->myAddressList->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        ui->myAddressList->setAlternatingRowColors(true);
        ui->myAddressList->setSortingEnabled(true);
        ui->myAddressList->verticalHeader()->hide();

        ui->listAssets->setModel(assetFilterProxy);
        ui->listAssets->horizontalHeader()->setStretchLastSection(true);
        ui->listAssets->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        ui->listAssets->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        ui->listAssets->setAlternatingRowColors(true);
        ui->listAssets->verticalHeader()->hide();

        AssignQualifier *assignQualifier = new AssignQualifier(platformStyle, this);
        assignQualifier->setWalletModel(_model);
        assignQualifier->setObjectName("tab_assign_qualifier");
        connect(assignQualifier->getUI()->buttonSubmit, SIGNAL(clicked()), this, SLOT(assignQualifierClicked()));
        connect(assignQualifier->getUI()->buttonCheck,  SIGNAL(clicked()), this, SLOT(checkQualifierClicked()));
        ui->tabWidget->addTab(assignQualifier, "Assign/Remove Qualifier");

        FreezeAddress *freezeAddress = new FreezeAddress(platformStyle, this);
        freezeAddress->setWalletModel(_model);
        freezeAddress->setObjectName("tab_freeze_address");
        connect(freezeAddress->getUI()->buttonSubmit, SIGNAL(clicked()), this, SLOT(freezeAddressClicked()));
        connect(freezeAddress->getUI()->buttonCheck,  SIGNAL(clicked()), this, SLOT(checkFreezeClicked()));
        ui->tabWidget->addTab(freezeAddress, "Restrict Addresses/Global");
    }
}

RestrictedAssetsDialog::~RestrictedAssetsDialog()
{
    delete ui;
}

void RestrictedAssetsDialog::setupStyling(const PlatformStyle *platformStyle)
{
    /** Create the shadow effects on the frames */
    ui->frameAssetBalance->setGraphicsEffect(GUIUtil::getShadowEffect());
    ui->frameAddressList->setGraphicsEffect(GUIUtil::getShadowEffect());
    ui->tabFrame->setGraphicsEffect(GUIUtil::getShadowEffect());
}

QWidget *RestrictedAssetsDialog::setupTabChain(QWidget *prev)
{
    return prev;
}

void RestrictedAssetsDialog::setBalance(const interfaces::WalletBalances& balances)
{
    if(model && model->getOptionsModel())
    {
        ui->labelBalance->setText(BitcoinUnits::formatWithUnit(model->getOptionsModel()->getDisplayUnit(), balances.balance));
    }
}

void RestrictedAssetsDialog::updateDisplayUnit()
{
    setBalance(model->getCachedBalance());
}

bool RestrictedAssetsDialog::confirmAndSend(const QString& title, const QString& question, const CTransactionRef& tx, CAmount fee)
{
    QString text = question;
    if (fee > 0) {
        text.append("<hr /><span style='color:#aa0000;'>");
        text.append(BitcoinUnits::formatHtmlWithUnit(model->getOptionsModel()->getDisplayUnit(), fee));
        text.append("</span> ");
        text.append(tr("added as transaction fee"));
    }

    const bool can_sign{!model->wallet().privateKeysDisabled()};
    SendConfirmationDialog confirmationDialog(title, text, "", "", SEND_CONFIRM_DELAY, /*enable_send=*/can_sign, /*always_show_unsigned=*/true, this);
    confirmationDialog.exec();
    const auto retval = static_cast<QMessageBox::StandardButton>(confirmationDialog.result());

    if (retval == QMessageBox::Save) {
        // "Create Unsigned": the PSBT goes to the clipboard and can be saved
        CMutableTransaction mtx{*tx};
        for (CTxIn& txin : mtx.vin) {
            txin.scriptSig.clear();
            txin.scriptWitness.SetNull();
        }
        PartiallySignedTransaction psbtx(mtx);
        bool complete = false;
        if (model->wallet().fillPSBT(std::nullopt, /*sign=*/false, /*bip32derivs=*/true, /*n_signed=*/nullptr, psbtx, complete)) {
            QMessageBox::critical(this, tr("Error"), tr("Failed to create PSBT"));
            return false;
        }
        DataStream ssTx{};
        ssTx << psbtx;
        GUIUtil::setClipboard(EncodeBase64(ssTx.str()).c_str());
        QMessageBox msgBox(this);
        msgBox.setText(tr("Unsigned Transaction", "PSBT copied"));
        msgBox.setInformativeText(tr("The PSBT has been copied to the clipboard. You can also save it."));
        msgBox.setStandardButtons(QMessageBox::Save | QMessageBox::Discard);
        msgBox.setDefaultButton(QMessageBox::Discard);
        msgBox.setObjectName("psbt_copied_message");
        if (msgBox.exec() == QMessageBox::Save) {
            QString selectedFilter;
            QString filename = GUIUtil::getSaveFileName(this, tr("Save Transaction Data"), "",
                tr("Partially Signed Transaction (Binary)") + QLatin1String(" (*.psbt)"), &selectedFilter);
            if (!filename.isEmpty()) {
                std::ofstream out{filename.toLocal8Bit().data(), std::ofstream::out | std::ofstream::binary};
                out << ssTx.str();
            }
        }
        return false;
    }
    if (retval != QMessageBox::Yes) return false;

    wallet::CWallet* pwallet = model->wallet().wallet();
    std::pair<int, std::string> error;
    std::string txid;
    CTransactionRef send_tx{tx};
    if (!pwallet || !wallet::SendAssetTransaction(*pwallet, send_tx, error, txid)) {
        QMessageBox::critical(this, tr("Error"), pwallet ? QString::fromStdString(error.second) : tr("Wallet not available."));
        return false;
    }
    QMessageBox::information(this, tr("Success"),
        tr("Transaction sent successfully.\nTxID: %1").arg(QString::fromStdString(txid)));
    return true;
}

void RestrictedAssetsDialog::freezeAddressClicked()
{
    // As on the Send and Transfer Assets pages: a wallet still syncing may not know its coins
    if (model->node().isInitialBlockDownload()) {
        GUIUtil::SyncWarningMessage syncWarning(this);
        if (!syncWarning.showTransactionSyncWarningMessage()) return;
    }

    wallet::CWallet* pwallet = model->wallet().wallet();
    if (!pwallet) {
        QMessageBox::critical(this, tr("Error"), tr("Wallet not available."));
        return;
    }

    // Get the freeze tab widget
    FreezeAddress *freezeTab = findChild<FreezeAddress*>("tab_freeze_address");
    if (!freezeTab) return;
    Ui::FreezeAddress *fui = freezeTab->getUI();

    // Get the restricted asset name from combo box
    QString assetName = fui->assetComboBox->currentText();
    if (assetName.isEmpty()) {
        QMessageBox::warning(this, tr("Error"), tr("Please select a restricted asset."));
        return;
    }
    std::string asset_name = assetName.toStdString();
    if (asset_name[0] != RESTRICTED_CHAR)
        asset_name = std::string(1, RESTRICTED_CHAR) + asset_name;

    // Determine the operation from radio buttons
    bool isGlobal = fui->radioButtonGlobalFreeze->isChecked() || fui->radioButtonGlobalUnfreeze->isChecked();
    bool isFreeze = fui->radioButtonFreezeAddress->isChecked() || fui->radioButtonGlobalFreeze->isChecked();
    int8_t flag = isFreeze ? 1 : 0;

    if (!fui->radioButtonFreezeAddress->isChecked() && !fui->radioButtonUnfreezeAddress->isChecked() &&
        !fui->radioButtonGlobalFreeze->isChecked() && !fui->radioButtonGlobalUnfreeze->isChecked()) {
        QMessageBox::warning(this, tr("Error"), tr("Please select a freeze/unfreeze option."));
        return;
    }

    // The address to freeze or unfreeze
    const QString address = isGlobal ? QString() : fui->lineEditAddress->text().trimmed();
    if (!isGlobal) {
        if (address.isEmpty()) {
            QMessageBox::warning(this, tr("Error"), tr("Please enter an address to freeze/unfreeze."));
            return;
        }
        const CTxDestination addr_dest{DecodeDestination(address.toStdString())};
        if (std::get_if<PKHash>(&addr_dest) == nullptr) {
            QMessageBox::warning(this, tr("Error"), tr("Address must use legacy (P2PKH) format. SegWit and bech32 addresses are not supported."));
            return;
        }
    }

    // Consensus refuses a freeze or unfreeze that changes nothing, so say so before building it.
    // cs_main is held for the lookup only.
    if (passets) {
        const std::string addr{address.toStdString()};
        const bool frozen = WITH_LOCK(cs_main, return isGlobal ? passets->CheckForGlobalRestriction(asset_name, true)
                                                               : passets->CheckForAddressRestriction(asset_name, addr, true));
        if (frozen == isFreeze) {
            QString why;
            if (isGlobal) {
                why = isFreeze ? tr("%1 is already frozen for every address.").arg(assetName)
                               : tr("%1 is not frozen globally, so there is nothing to unfreeze.").arg(assetName);
            } else {
                why = isFreeze ? tr("Address %1 is already frozen for %2.").arg(address, assetName)
                               : tr("Address %1 is not frozen for %2, so there is nothing to unfreeze.").arg(address, assetName);
            }
            QMessageBox::warning(this, tr("Nothing to change"), why);
            return;
        }
    }

    // Get optional asset data
    std::string asset_data = fui->lineEditAssetData->text().trimmed().toStdString();
    // A transfer carries a 34 byte IPFS hash or a 32 byte transaction id. Anything else,
    // an ANS id included, would be left out of the transaction without a word.
    const std::string asset_data_decoded{DecodeAssetData(asset_data)};
    if (std::string reason; !asset_data.empty() &&
        ((asset_data_decoded.size() != 34 && asset_data_decoded.size() != 32) || !CheckEncoded(asset_data_decoded, reason))) {
        QMessageBox::warning(this, tr("Error"), tr("The IPFS / Hash field must hold an IPFS hash (Qm...) or a transaction id."));
        return;
    }

    // Get change address
    std::string change_address;
    const bool custom_change{fui->checkBoxChangeAddress->isChecked() && !fui->lineEditChangeAddress->text().isEmpty()};
    if (custom_change) {
        change_address = fui->lineEditChangeAddress->text().trimmed().toStdString();
        CTxDestination dest = DecodeDestination(change_address);
        if (std::get_if<PKHash>(&dest) == nullptr) {
            QMessageBox::warning(this, tr("Error"), tr("Change address must use legacy (P2PKH) format."));
            return;
        }
    }

    // Asked for once the form has passed every check that needs no key
    WalletModel::UnlockContext ctx(model->requestUnlock());
    if (!ctx.isValid()) return;

    // Build the transaction. No lock is taken here: the wallet takes its own, and one held
    // here would stay held while the message boxes below wait for the user.
    if (change_address.empty()) {
        auto op_dest = pwallet->GetNewDestination(OutputType::LEGACY, "");
        if (!op_dest) {
            QMessageBox::critical(this, tr("Error"), tr("Failed to generate change address."));
            return;
        }
        change_address = EncodeDestination(*op_dest);
    }

    std::string ownerName = RestrictedNameToOwnerName(asset_name);
    std::vector<std::pair<CAssetTransfer, std::string>> vTransfers;
    CAssetTransfer assetTransfer(ownerName, OWNER_ASSET_AMOUNT, asset_data_decoded, 0);
    vTransfers.emplace_back(std::make_pair(assetTransfer, change_address));

    wallet::CCoinControl ctrl;
    ctrl.destChange = DecodeDestination(change_address);
    // A change address the user named takes the asset change as well
    if (custom_change) ctrl.destAssetChange = ctrl.destChange;

    CTransactionRef tx;
    CAmount nFeeRequired;
    std::pair<int, std::string> error;

    if (isGlobal) {
        std::vector<CNullAssetTxData> nullGlobalRestrictionData;
        nullGlobalRestrictionData.emplace_back(asset_name, flag);
        if (!wallet::CreateTransferAssetTransaction(*pwallet, ctrl, vTransfers, "", error, tx, nFeeRequired, nullptr, &nullGlobalRestrictionData)) {
            QMessageBox::critical(this, tr("Error"), QString::fromStdString(error.second));
            return;
        }
    } else {
        std::vector<std::pair<CNullAssetTxData, std::string>> nullAssetTxData;
        nullAssetTxData.emplace_back(CNullAssetTxData(asset_name, flag), address.toStdString());
        if (!wallet::CreateTransferAssetTransaction(*pwallet, ctrl, vTransfers, "", error, tx, nFeeRequired, &nullAssetTxData)) {
            QMessageBox::critical(this, tr("Error"), QString::fromStdString(error.second));
            return;
        }
    }

    const QString asset_html{"<b>" + GUIUtil::HtmlEscape(assetName) + "</b>"};
    const QString question = isGlobal
        ? (isFreeze ? tr("Freeze %1 for every address?") : tr("Unfreeze %1 for every address?")).arg(asset_html)
        : (isFreeze ? tr("Freeze %1 for address %2?") : tr("Unfreeze %1 for address %2?"))
              .arg(asset_html, "<span style='font-family: monospace;'>" + GUIUtil::HtmlEscape(address) + "</span>");
    // Sent: the same change a second time would only be refused, by the mempool or by the next block
    if (confirmAndSend(isFreeze ? tr("Confirm freeze") : tr("Confirm unfreeze"), question, tx, nFeeRequired)) {
        fui->lineEditAddress->clear();
    }
}

void RestrictedAssetsDialog::assignQualifierClicked()
{
    // As on the Send and Transfer Assets pages: a wallet still syncing may not know its coins
    if (model->node().isInitialBlockDownload()) {
        GUIUtil::SyncWarningMessage syncWarning(this);
        if (!syncWarning.showTransactionSyncWarningMessage()) return;
    }

    wallet::CWallet* pwallet = model->wallet().wallet();
    if (!pwallet) {
        QMessageBox::critical(this, tr("Error"), tr("Wallet not available."));
        return;
    }

    // Get the qualifier tab widget
    AssignQualifier *qualifierTab = findChild<AssignQualifier*>("tab_assign_qualifier");
    if (!qualifierTab) return;
    Ui::AssignQualifier *qui = qualifierTab->getUI();

    // Get qualifier name from combo box
    QString qualifierName = qui->assetComboBox->currentText();
    if (qualifierName.isEmpty()) {
        QMessageBox::warning(this, tr("Error"), tr("Please select a qualifier asset."));
        return;
    }
    std::string tag_name = qualifierName.toStdString();
    if (tag_name[0] != QUALIFIER_CHAR)
        tag_name = std::string(1, QUALIFIER_CHAR) + tag_name;

    // Determine assign (1) or remove (0) from the type combo box
    int assignTypeIndex = qui->assignTypeComboBox->currentIndex();
    int8_t flag = (assignTypeIndex == 0) ? 1 : 0;

    // Get the target address
    const QString address = qui->lineEditAddress->text().trimmed();
    std::string to_address = address.toStdString();
    if (to_address.empty()) {
        QMessageBox::warning(this, tr("Error"), tr("Please enter an address."));
        return;
    }
    CTxDestination to_dest = DecodeDestination(to_address);
    if (std::get_if<PKHash>(&to_dest) == nullptr) {
        QMessageBox::warning(this, tr("Error"), tr("Address must use legacy (P2PKH) format. SegWit and bech32 addresses are not supported."));
        return;
    }

    // Consensus refuses to assign a qualifier the address has, or remove one it does not,
    // so say so before building it. cs_main is held for the lookup only.
    if (passets) {
        const bool has = WITH_LOCK(cs_main, return passets->CheckForAddressQualifier(tag_name, to_address, true));
        if (has == (flag == 1)) {
            QMessageBox::warning(this, tr("Nothing to change"),
                flag == 1 ? tr("Address %1 already has qualifier %2.").arg(address, qualifierName)
                          : tr("Address %1 does not have qualifier %2, so there is nothing to remove.").arg(address, qualifierName));
            return;
        }
    }

    // Get optional asset data
    std::string asset_data = qui->lineEditAssetData->text().trimmed().toStdString();
    // A transfer carries a 34 byte IPFS hash or a 32 byte transaction id. Anything else,
    // an ANS id included, would be left out of the transaction without a word.
    const std::string asset_data_decoded{DecodeAssetData(asset_data)};
    if (std::string reason; !asset_data.empty() &&
        ((asset_data_decoded.size() != 34 && asset_data_decoded.size() != 32) || !CheckEncoded(asset_data_decoded, reason))) {
        QMessageBox::warning(this, tr("Error"), tr("The IPFS / Hash field must hold an IPFS hash (Qm...) or a transaction id."));
        return;
    }

    // Get change address
    std::string change_address;
    const bool custom_change{qui->checkBoxChangeAddress->isChecked() && !qui->lineEditChangeAddress->text().isEmpty()};
    if (custom_change) {
        change_address = qui->lineEditChangeAddress->text().trimmed().toStdString();
        CTxDestination dest = DecodeDestination(change_address);
        if (std::get_if<PKHash>(&dest) == nullptr) {
            QMessageBox::warning(this, tr("Error"), tr("Change address must use legacy (P2PKH) format."));
            return;
        }
    }

    // Asked for once the form has passed every check that needs no key
    WalletModel::UnlockContext ctx(model->requestUnlock());
    if (!ctx.isValid()) return;

    // Build the transaction. No lock is taken here: the wallet takes its own, and one held
    // here would stay held while the message boxes below wait for the user.
    if (change_address.empty()) {
        auto op_dest = pwallet->GetNewDestination(OutputType::LEGACY, "");
        if (!op_dest) {
            QMessageBox::critical(this, tr("Error"), tr("Failed to generate change address."));
            return;
        }
        change_address = EncodeDestination(*op_dest);
    }

    // Transfer qualifier token to self (change address) to prove ownership
    std::vector<std::pair<CAssetTransfer, std::string>> vTransfers;
    CAssetTransfer assetTransfer(tag_name, QUALIFIER_ASSET_MIN_AMOUNT, asset_data_decoded, 0);
    vTransfers.emplace_back(std::make_pair(assetTransfer, change_address));

    // Attach null asset tx data to tag/untag the address
    std::vector<std::pair<CNullAssetTxData, std::string>> nullAssetTxData;
    CNullAssetTxData nullData(tag_name, flag);
    nullAssetTxData.emplace_back(std::make_pair(nullData, to_address));

    wallet::CCoinControl ctrl;
    ctrl.destChange = DecodeDestination(change_address);
    // A change address the user named takes the asset change as well
    if (custom_change) ctrl.destAssetChange = ctrl.destChange;

    CTransactionRef tx;
    CAmount nFeeRequired;
    std::pair<int, std::string> error;

    if (!wallet::CreateTransferAssetTransaction(*pwallet, ctrl, vTransfers, "", error, tx, nFeeRequired, &nullAssetTxData)) {
        QMessageBox::critical(this, tr("Error"), QString::fromStdString(error.second));
        return;
    }

    const QString question = (flag == 1 ? tr("Assign qualifier %1 to address %2?") : tr("Remove qualifier %1 from address %2?"))
        .arg("<b>" + GUIUtil::HtmlEscape(qualifierName) + "</b>",
             "<span style='font-family: monospace;'>" + GUIUtil::HtmlEscape(address) + "</span>");
    // Sent: the same change a second time would only be refused, by the mempool or by the next block
    if (confirmAndSend(flag == 1 ? tr("Confirm adding qualifier") : tr("Confirm removing qualifier"), question, tx, nFeeRequired)) {
        qui->lineEditAddress->clear();
    }
}

void RestrictedAssetsDialog::checkFreezeClicked()
{
    FreezeAddress *freezeTab = findChild<FreezeAddress*>("tab_freeze_address");
    if (!freezeTab) return;
    Ui::FreezeAddress *fui = freezeTab->getUI();

    QString assetName = fui->assetComboBox->currentText();
    if (assetName.isEmpty()) {
        QMessageBox::warning(this, tr("Check"), tr("Please select a restricted asset."));
        return;
    }
    std::string asset_name = assetName.toStdString();
    if (asset_name[0] != RESTRICTED_CHAR)
        asset_name = std::string(1, RESTRICTED_CHAR) + asset_name;

    if (!passets) {
        QMessageBox::warning(this, tr("Check"), tr("Asset cache not available."));
        return;
    }

    // cs_main is held for the lookup only, not while a message box is up
    bool isGlobal = fui->radioButtonGlobalFreeze->isChecked() || fui->radioButtonGlobalUnfreeze->isChecked();
    if (isGlobal) {
        bool frozen = WITH_LOCK(cs_main, return passets->CheckForGlobalRestriction(asset_name));
        QMessageBox::information(this, tr("Global Restriction Status"),
            frozen ? tr("%1 is currently globally frozen (all trading restricted).").arg(assetName)
                   : tr("%1 is not globally frozen.").arg(assetName));
    } else {
        QString address = fui->lineEditAddress->text().trimmed();
        if (address.isEmpty()) {
            QMessageBox::warning(this, tr("Check"), tr("Please enter an address to check."));
            return;
        }
        // Anything that is not an address would be reported as not frozen
        const CTxDestination dest{DecodeDestination(address.toStdString())};
        if (std::get_if<PKHash>(&dest) == nullptr) {
            QMessageBox::warning(this, tr("Check"), tr("Address must use legacy (P2PKH) format. SegWit and bech32 addresses are not supported."));
            return;
        }
        bool frozen = WITH_LOCK(cs_main, return passets->CheckForAddressRestriction(asset_name, address.toStdString(), true));
        QMessageBox::information(this, tr("Address Restriction Status"),
            frozen ? tr("Address %1 is currently frozen for %2.").arg(address).arg(assetName)
                   : tr("Address %1 is not frozen for %2.").arg(address).arg(assetName));
    }
}

void RestrictedAssetsDialog::checkQualifierClicked()
{
    AssignQualifier *qualifierTab = findChild<AssignQualifier*>("tab_assign_qualifier");
    if (!qualifierTab) return;
    Ui::AssignQualifier *qui = qualifierTab->getUI();

    QString qualifierName = qui->assetComboBox->currentText();
    if (qualifierName.isEmpty()) {
        QMessageBox::warning(this, tr("Check"), tr("Please select a qualifier asset."));
        return;
    }
    std::string tag_name = qualifierName.toStdString();
    if (tag_name[0] != QUALIFIER_CHAR)
        tag_name = std::string(1, QUALIFIER_CHAR) + tag_name;

    QString address = qui->lineEditAddress->text().trimmed();
    if (address.isEmpty()) {
        QMessageBox::warning(this, tr("Check"), tr("Please enter an address to check."));
        return;
    }
    // Anything that is not an address would be reported as not having the qualifier
    const CTxDestination dest{DecodeDestination(address.toStdString())};
    if (std::get_if<PKHash>(&dest) == nullptr) {
        QMessageBox::warning(this, tr("Check"), tr("Address must use legacy (P2PKH) format. SegWit and bech32 addresses are not supported."));
        return;
    }

    if (!passets) {
        QMessageBox::warning(this, tr("Check"), tr("Asset cache not available."));
        return;
    }

    bool hasQualifier = WITH_LOCK(cs_main, return passets->CheckForAddressQualifier(tag_name, address.toStdString(), true));
    QMessageBox::information(this, tr("Qualifier Status"),
        hasQualifier ? tr("Address %1 has qualifier %2.").arg(address).arg(qualifierName)
                     : tr("Address %1 does not have qualifier %2.").arg(address).arg(qualifierName));
}
