// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.


#include <qt/reissueassetdialog.h>
#include <qt/addresstablemodel.h>
#include <assets/ans.h>
#include <assets/assets.h>
#include <assets/assetdb.h>
#include <assets/assettypes.h>
#include <assets/cbor.h>
#include <qt/assettablemodel.h>
#include <qt/bitcoinunits.h>
#include <qt/clientmodel.h>
#include <interfaces/node.h>
#include <interfaces/wallet.h>
#include <qt/coincontroldialog.h>
#include <core_io.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/optionsmodel.h>
#include <qt/platformstyle.h>
#include <qt/sendcoinsdialog.h>
#include <qt/forms/ui_reissueassetdialog.h>
#include <univalue.h>
#include <qt/walletmodel.h>

#include <key_io.h>
#include <policy/policy.h>
#include <addresstype.h>
#include <outputtype.h>
#include <validation.h>
#include <wallet/wallet.h>
#include <wallet/spend.h>

#include <wallet/coincontrol.h>
#include <wallet/asset_tx.h>
#include <policy/fees.h>
#include <psbt.h>
#include <util/strencodings.h>
#include <fstream>

#include <QClipboard>
#include <QCompleter>
#include <QDebug>
#include <QDesktopServices>
#include <QGraphicsDropShadowEffect>
#include <QMessageBox>
#include <QPointer>
#include <QSignalBlocker>
#include <QModelIndex>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QStringListModel>
#include <QUrl>
#include <thread>

static const int confTargets[] = {2, 4, 6, 12, 24, 48};
static int getConfTargetForIndex(int index) {
    int maxI = static_cast<int>(sizeof(confTargets)/sizeof(confTargets[0])) - 1;
    if (index < 0) return confTargets[0];
    if (index > maxI) return confTargets[maxI];
    return confTargets[index];
}
static int getIndexForConfTarget(int target) {
    for (unsigned int i = 0; i < sizeof(confTargets)/sizeof(confTargets[0]); i++)
        if (confTargets[i] >= target) return i;
    return sizeof(confTargets)/sizeof(confTargets[0]) - 1;
}


ReissueAssetDialog::ReissueAssetDialog(const PlatformStyle* _platformStyle, QWidget* parent) : QDialog(parent),
                                                                                               ui(new Ui::ReissueAssetDialog),
                                                                                               platformStyle(_platformStyle),
                                                                                               m_coin_control(std::make_unique<wallet::CCoinControl>())
{
    ui->setupUi(this);
    setWindowTitle("Reissue Assets");

    if (!IsAvianNameSystemDeployed()) {
        ui->ansBox->hide();
        ui->ansType->hide();
        ui->ansText->hide();
    }

    connect(ui->comboBox, SIGNAL(activated(int)), this, SLOT(onAssetSelected(int)));
    connect(ui->quantitySpinBox, SIGNAL(valueChanged(double)), this, SLOT(onQuantityChanged(double)));
    connect(ui->ipfsBox, SIGNAL(clicked()), this, SLOT(onIPFSStateChanged()));
    connect(ui->ansBox, SIGNAL(clicked()), this, SLOT(onANSStateChanged()));
    connect(ui->openIpfsButton, SIGNAL(clicked()), this, SLOT(openIpfsBrowser()));
    connect(ui->ipfsText, SIGNAL(textChanged(QString)), this, SLOT(onIPFSHashChanged(QString)));
    connect(ui->ansText, SIGNAL(textChanged(QString)), this, SLOT(onANSDataChanged(QString)));
    connect(ui->ansType, SIGNAL(currentIndexChanged(int)), this, SLOT(onANSTypeChanged(int)));
    connect(ui->ansCborAddrEdit, SIGNAL(textChanged(QString)), this, SLOT(onANSDataChanged(QString)));
    connect(ui->ansCborNameEdit, SIGNAL(textChanged(QString)), this, SLOT(onANSDataChanged(QString)));
    connect(ui->ansCborAvatarEdit, SIGNAL(textChanged(QString)), this, SLOT(onANSDataChanged(QString)));
    connect(ui->ansCborBannerEdit, SIGNAL(textChanged(QString)), this, SLOT(onANSDataChanged(QString)));
    connect(ui->ansCborUrlEdit, SIGNAL(textChanged(QString)), this, SLOT(onANSDataChanged(QString)));
    connect(ui->addressText, SIGNAL(textChanged(QString)), this, SLOT(onAddressNameChanged(QString)));
    connect(ui->addressText, &QLineEdit::editingFinished, this, &ReissueAssetDialog::onAddressEditingFinished);
    connect(ui->reissueAssetButton, SIGNAL(clicked()), this, SLOT(onReissueAssetClicked()));
    connect(ui->reissuableBox, SIGNAL(clicked()), this, SLOT(onReissueBoxChanged()));
    connect(ui->unitSpinBox, SIGNAL(valueChanged(int)), this, SLOT(onUnitChanged(int)));
    connect(ui->clearButton, SIGNAL(clicked()), this, SLOT(onClearButtonClicked()));
    connect(ui->lineEditVerifierString, SIGNAL(textChanged(QString)), this, SLOT(onVerifierStringChanged(QString)));
    this->asset = new CNewAsset();
    asset->SetNull();

    GUIUtil::setupAddressWidget(ui->lineEditCoinControlChange, this);

    // Coin Control
    connect(ui->pushButtonCoinControl, SIGNAL(clicked()), this, SLOT(coinControlButtonClicked()));
    connect(ui->checkBoxCoinControlChange, SIGNAL(stateChanged(int)), this, SLOT(coinControlChangeChecked(int)));
    connect(ui->lineEditCoinControlChange, SIGNAL(textEdited(const QString&)), this, SLOT(coinControlChangeEdited(const QString&)));

    // Coin Control: clipboard actions
    QAction* clipboardQuantityAction = new QAction(tr("Copy quantity"), this);
    QAction* clipboardAmountAction = new QAction(tr("Copy amount"), this);
    QAction* clipboardFeeAction = new QAction(tr("Copy fee"), this);
    QAction* clipboardAfterFeeAction = new QAction(tr("Copy after fee"), this);
    QAction* clipboardBytesAction = new QAction(tr("Copy bytes"), this);
    QAction* clipboardLowOutputAction = new QAction(tr("Copy dust"), this);
    QAction* clipboardChangeAction = new QAction(tr("Copy change"), this);
    connect(clipboardQuantityAction, SIGNAL(triggered()), this, SLOT(coinControlClipboardQuantity()));
    connect(clipboardAmountAction, SIGNAL(triggered()), this, SLOT(coinControlClipboardAmount()));
    connect(clipboardFeeAction, SIGNAL(triggered()), this, SLOT(coinControlClipboardFee()));
    connect(clipboardAfterFeeAction, SIGNAL(triggered()), this, SLOT(coinControlClipboardAfterFee()));
    connect(clipboardBytesAction, SIGNAL(triggered()), this, SLOT(coinControlClipboardBytes()));
    connect(clipboardLowOutputAction, SIGNAL(triggered()), this, SLOT(coinControlClipboardLowOutput()));
    connect(clipboardChangeAction, SIGNAL(triggered()), this, SLOT(coinControlClipboardChange()));
    ui->labelCoinControlQuantity->addAction(clipboardQuantityAction);
    ui->labelCoinControlAmount->addAction(clipboardAmountAction);
    ui->labelCoinControlFee->addAction(clipboardFeeAction);
    ui->labelCoinControlAfterFee->addAction(clipboardAfterFeeAction);
    ui->labelCoinControlBytes->addAction(clipboardBytesAction);
    ui->labelCoinControlLowOutput->addAction(clipboardLowOutputAction);
    ui->labelCoinControlChange->addAction(clipboardChangeAction);

    // init transaction fee section
    QSettings settings;
    if (!settings.contains("fFeeSectionMinimized"))
        settings.setValue("fFeeSectionMinimized", true);
    if (!settings.contains("nFeeRadio") && settings.contains("nTransactionFee") && settings.value("nTransactionFee").toLongLong() > 0) // compatibility
        settings.setValue("nFeeRadio", 1);                                                                                             // custom
    if (!settings.contains("nFeeRadio"))
        settings.setValue("nFeeRadio", 0); // recommended
    if (!settings.contains("nSmartFeeSliderPosition"))
        settings.setValue("nSmartFeeSliderPosition", 0);
    if (!settings.contains("nTransactionFee"))
        settings.setValue("nTransactionFee", (qint64)10000); // default transaction fee
    if (!settings.contains("fPayOnlyMinFee"))
        settings.setValue("fPayOnlyMinFee", false);
    ui->groupFee->setId(ui->radioSmartFee, 0);
    ui->groupFee->setId(ui->radioCustomFee, 1);
    ui->groupFee->button((int)std::max(0, std::min(1, settings.value("nFeeRadio").toInt())))->setChecked(true);
    ui->customFee->setValue(settings.value("nTransactionFee").toLongLong());
    ui->checkBoxMinimumFee->setChecked(settings.value("fPayOnlyMinFee").toBool());
    minimizeFeeSection(settings.value("fFeeSectionMinimized").toBool());

    if (darkModeEnabled) {
        formatGreen = "<font color=#c8c8c8>%1%2</font> <font color=#00e676><b>%3</b></font>";
        formatBlack = "<font color=#c8c8c8>%1%2 <b>%3</b></font>";
    } else {
        formatGreen = "<font color=#000000>%1%2</font> <font color=#007700><b>%3</b></font>";
        formatBlack = "<font color=#000000>%1%2 <b>%3</b></font>";
    }

    setupCoinControlFrame(platformStyle);
    setupAssetDataView(platformStyle);
    setupFeeControl(platformStyle);

    /** Setup the asset list combobox */
    stringModel = new QStringListModel;

    proxy = new QSortFilterProxyModel;
    proxy->setSourceModel(stringModel);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);

    ui->comboBox->setModel(proxy);
    ui->comboBox->setEditable(true);
    ui->comboBox->lineEdit()->setPlaceholderText(tr("Select an asset to reissue.."));
    ui->comboBox->lineEdit()->setToolTip(tr("Select the asset you want to reissue."));

    completer = new QCompleter(proxy, this);
    completer->setCompletionMode(QCompleter::PopupCompletion);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    ui->comboBox->setCompleter(completer);
    adjustSize();


    ui->addressText->installEventFilter(this);
    ui->comboBox->installEventFilter(this);
    ui->lineEditVerifierString->installEventFilter(this);
}

void ReissueAssetDialog::setClientModel(ClientModel* _clientModel)
{
    this->clientModel = _clientModel;

    if (_clientModel) {
        connect(_clientModel, SIGNAL(numBlocksChanged(int, QDateTime, double, bool)), this, SLOT(updateSmartFeeLabel()));
    }
}

void ReissueAssetDialog::setModel(WalletModel* _model)
{
    this->model = _model;

    if (_model && _model->getOptionsModel()) {
        setBalance(_model->getCachedBalance());
        connect(_model, &WalletModel::balanceChanged, this, &ReissueAssetDialog::setBalance);
        connect(_model->getOptionsModel(), &OptionsModel::displayUnitChanged, this, &ReissueAssetDialog::updateDisplayUnit);

        // The list follows the owner tokens of the wallet while the page is shown, and new
        // blocks: a restricted asset issued to an address outside the wallet changes no balance
        const auto refresh = [this] { if (isVisible()) updateAssetsList(); };
        connect(_model->getAssetTableModel(), &QAbstractItemModel::layoutChanged, this, refresh);
        connect(&_model->clientModel(), &ClientModel::numBlocksChanged, this, refresh);
        updateDisplayUnit();

        // Coin Control
        connect(_model->getOptionsModel(), &OptionsModel::displayUnitChanged, this, &ReissueAssetDialog::coinControlUpdateLabels);
        connect(_model->getOptionsModel(), &OptionsModel::coinControlFeaturesChanged, this, &ReissueAssetDialog::coinControlFeatureChanged);
        bool fCoinControlEnabled = _model->getOptionsModel()->getCoinControlFeatures();
        ui->frameCoinControl->setVisible(fCoinControlEnabled);
        ui->addressText->setVisible(fCoinControlEnabled);
        ui->addressLabel->setVisible(fCoinControlEnabled);
        coinControlUpdateLabels();

        // Custom Fee Control
        ui->frameFee->setVisible(true); // custom fee features always enabled

        // fee section
        for (const int& n : confTargets) {
            ui->confTargetSelector->addItem(tr("%1 (%2 blocks)").arg(GUIUtil::formatNiceTimeOffset(n * Params().GetConsensus().nPowTargetSpacing)).arg(n));
        }
        connect(ui->confTargetSelector, SIGNAL(currentIndexChanged(int)), this, SLOT(updateSmartFeeLabel()));
        connect(ui->confTargetSelector, SIGNAL(currentIndexChanged(int)), this, SLOT(coinControlUpdateLabels()));

        connect(ui->groupFee, &QButtonGroup::idClicked, this, &ReissueAssetDialog::updateFeeSectionControls);
        connect(ui->groupFee, &QButtonGroup::idClicked, this, &ReissueAssetDialog::coinControlUpdateLabels);
        connect(ui->customFee, SIGNAL(valueChanged()), this, SLOT(coinControlUpdateLabels()));
        connect(ui->checkBoxMinimumFee, SIGNAL(stateChanged(int)), this, SLOT(setMinimumFee()));
        connect(ui->checkBoxMinimumFee, SIGNAL(stateChanged(int)), this, SLOT(updateFeeSectionControls()));
        connect(ui->checkBoxMinimumFee, SIGNAL(stateChanged(int)), this, SLOT(coinControlUpdateLabels()));
        //        connect(ui->optInRBF, SIGNAL(stateChanged(int)), this, SLOT(updateSmartFeeLabel()));
        //        connect(ui->optInRBF, SIGNAL(stateChanged(int)), this, SLOT(coinControlUpdateLabels()));
        ui->customFee->setSingleStep(model->wallet().getRequiredFee(1000));
        updateFeeSectionControls();
        updateMinFeeLabel();
        updateSmartFeeLabel();

        // set default rbf checkbox state
        //        ui->optInRBF->setCheckState(model->getDefaultWalletRbf() ? Qt::Checked : Qt::Unchecked);
        ui->optInRBF->hide();

        // set the smartfee-sliders default value (wallets default conf.target or last stored value)
        QSettings settings;
        if (settings.value("nSmartFeeSliderPosition").toInt() != 0) {
            // migrate nSmartFeeSliderPosition to nConfTarget
            // nConfTarget is available since 0.15 (replaced nSmartFeeSliderPosition)
            int nConfirmTarget = 25 - settings.value("nSmartFeeSliderPosition").toInt(); // 25 == old slider range
            settings.setValue("nConfTarget", nConfirmTarget);
            settings.remove("nSmartFeeSliderPosition");
        }
        if (settings.value("nConfTarget").toInt() == 0)
            ui->confTargetSelector->setCurrentIndex(getIndexForConfTarget(6)); // default confirm target
        else
            ui->confTargetSelector->setCurrentIndex(getIndexForConfTarget(settings.value("nConfTarget").toInt()));

        ui->reissueCostLabel->setText(tr("Cost") + ": " + BitcoinUnits::formatWithUnit(model->getOptionsModel()->getDisplayUnit(), GetBurnAmount(AssetType::REISSUE)));
        ui->reissueCostLabel->setStyleSheet("font-weight: bold");

        // Setup the default values
        setUpValues();

        restrictedAssetUnselected();

        adjustSize();
    }
}

ReissueAssetDialog::~ReissueAssetDialog()
{
    delete ui;
    delete asset;
}

bool ReissueAssetDialog::eventFilter(QObject* sender, QEvent* event)
{
    if (sender == ui->addressText) {
        if (event->type() == QEvent::FocusIn) {
            ui->addressText->setStyleSheet("");
        }
    } else if (sender == ui->lineEditVerifierString) {
        if (event->type() == QEvent::FocusIn) {
            hideInvalidVerifierStringMessage();
        }
    } else if (sender == ui->comboBox) {
        if (event->type() == QEvent::Show && m_pendingAssetName.isEmpty()) {
            updateAssetsList();
        }
    }
    return QWidget::eventFilter(sender, event);
}

/** Helper Methods */
void ReissueAssetDialog::setUpValues()
{
    if (!model)
        return;

    ui->reissuableBox->setCheckState(Qt::CheckState::Checked);
    ui->ipfsText->setDisabled(true);
    ui->ansText->setDisabled(true);
    ui->ansType->setDisabled(true);
    ui->ansCborWidget->hide();
    ui->ansCborWidget->setDisabled(true);
    if (!IsAvianNameSystemDeployed()) {
        ui->ansBox->hide();
        ui->ansText->hide();
        ui->ansType->hide();
    }
    ui->openIpfsButton->setDisabled(true);
    hideMessage();

    ui->unitExampleLabel->setStyleSheet("font-weight: bold");

    updateAssetsList();

    // Set style for current asset data
    ui->currentAssetData->viewport()->setAutoFillBackground(false);
    ui->currentAssetData->setFrameStyle(QFrame::NoFrame);

    // Set style for update asset data
    ui->updatedAssetData->viewport()->setAutoFillBackground(false);
    ui->updatedAssetData->setFrameStyle(QFrame::NoFrame);

    setDisplayedDataToNone();

    // Hide the reissue Warning Label
    ui->reissueWarningLabel->hide();

    // Setup ANS types
    QStringList listTypes;
    for (const auto type : ANSTypes)
        listTypes.append(QString::fromStdString(CAvianNameSystemID::enum_to_string(type).first));

    ui->ansType->addItems(listTypes);

    disableAll();
}

void ReissueAssetDialog::setupCoinControlFrame(const PlatformStyle* platformStyle)
{
    /** Create the shadow effects on the frames */
    ui->frameCoinControl->setGraphicsEffect(GUIUtil::getShadowEffect());
}

void ReissueAssetDialog::setupAssetDataView(const PlatformStyle* platformStyle)
{
    /** Update the scrollview*/
    ui->frame->setGraphicsEffect(GUIUtil::getShadowEffect());
    ui->frame_3->setGraphicsEffect(GUIUtil::getShadowEffect());
    ui->frame_2->setGraphicsEffect(GUIUtil::getShadowEffect());
}

void ReissueAssetDialog::setupFeeControl(const PlatformStyle* platformStyle)
{
    /** Create the shadow effects on the frames */
    ui->frameFee->setStyleSheet(QString(".QFrame#frameFee { border-top: 2px solid %1;padding-top: 20px}").arg(platformStyle->Avian_2B737F().name()));
    // ui->frameFee->setGraphicsEffect(GUIUtil::getShadowEffect());
}

void ReissueAssetDialog::setBalance(const interfaces::WalletBalances& balances)
{
    if (model && model->getOptionsModel()) {
        ui->labelBalance->setText(BitcoinUnits::formatWithUnit(model->getOptionsModel()->getDisplayUnit(), balances.balance));
    }
}

void ReissueAssetDialog::updateDisplayUnit()
{
    setBalance(model->getCachedBalance());
    ui->customFee->setDisplayUnit(model->getOptionsModel()->getDisplayUnit());
    updateMinFeeLabel();
    updateSmartFeeLabel();
}

void ReissueAssetDialog::toggleIPFSText()
{
    if (ui->ipfsBox->isChecked()) {
        ui->ipfsText->setDisabled(false);
    } else {
        ui->ipfsText->setDisabled(true);
    }

    buildUpdatedData();
    CheckFormState();
}

void ReissueAssetDialog::toggleANSText()
{
    if (ui->ansBox->isChecked()) {
        ui->ansType->setDisabled(false);
        CAvianNameSystemID::Type type = currentANSType();
        if (type == CAvianNameSystemID::PROFILE) {
            ui->ansText->setDisabled(true);
            ui->ansCborWidget->setDisabled(false);
            ui->ansCborWidget->show();
        } else {
            ui->ansText->setDisabled(false);
            ui->ansCborWidget->setDisabled(true);
            ui->ansCborWidget->hide();
        }
    } else {
        ui->ansText->setDisabled(true);
        ui->ansType->setDisabled(true);
        ui->ansCborWidget->setDisabled(true);
        ui->ansCborWidget->hide();
    }

    buildUpdatedData();
    CheckFormState();
}

CAvianNameSystemID::Type ReissueAssetDialog::currentANSType() const
{
    int idx = ui->ansType->currentIndex();
    if (m_ansSubMode) {
        if (idx >= 0 && idx < (int)ANSSubTypes.size())
            return ANSSubTypes[idx];
        return CAvianNameSystemID::XADDR;
    }
    if (idx >= 0 && idx < (int)ANSTypes.size())
        return ANSTypes[idx];
    return CAvianNameSystemID::ADDR;
}

void ReissueAssetDialog::setANSSubMode(bool subMode)
{
    if (m_ansSubMode == subMode) return;
    m_ansSubMode = subMode;

    ui->ansType->blockSignals(true);
    ui->ansType->clear();
    if (subMode) {
        for (const auto t : ANSSubTypes)
            ui->ansType->addItem(QString::fromStdString(CAvianNameSystemID::enum_to_string(t).first));
    } else {
        for (const auto t : ANSTypes)
            ui->ansType->addItem(QString::fromStdString(CAvianNameSystemID::enum_to_string(t).first));
    }
    ui->ansType->setCurrentIndex(0);
    ui->ansType->blockSignals(false);
}

void ReissueAssetDialog::showMessage(QString string)
{
    ui->messageLabel->setStyleSheet("color: red");
    ui->messageLabel->setText(string);
    ui->messageLabel->show();
}

void ReissueAssetDialog::showValidMessage(QString string)
{
    ui->messageLabel->setStyleSheet("color: green");
    ui->messageLabel->setText(string);
    ui->messageLabel->show();
}

void ReissueAssetDialog::hideMessage()
{
    ui->messageLabel->hide();
}

void ReissueAssetDialog::disableReissueButton()
{
    ui->reissueAssetButton->setDisabled(true);
}

void ReissueAssetDialog::enableReissueButton()
{
    ui->reissueAssetButton->setDisabled(false);
}

void ReissueAssetDialog::CheckFormState()
{
    disableReissueButton(); // Disable the button by default


    bool fReissuingRestricted = IsAssetNameAnRestricted(ui->comboBox->currentText().toStdString());

    // If asset is null
    if (asset->strName == "") {
        showMessage(tr("Asset data couldn't be found"));
        return;
    }

    // If the quantity is to large
    if (asset->nAmount + ui->quantitySpinBox->value() * COIN > MAX_MONEY) {
        showMessage(tr("Quantity is to large. Max is 21,000,000,000"));
        return;
    }

    // Check the destination address (must be legacy P2PKH)
    const CTxDestination dest = DecodeDestination(ui->addressText->text().toStdString());
    if (!ui->addressText->text().isEmpty()) {
        if (std::get_if<PKHash>(&dest) == nullptr) {
            showMessage(tr("Address must use legacy (P2PKH) format. SegWit and bech32 addresses are not supported."));
            return;
        }
    }

    if (ui->ipfsBox->isChecked()) {
        if (!checkIPFSHash(ui->ipfsText->text())) {
            ui->openIpfsButton->setDisabled(true);
            return;
        } else
            ui->openIpfsButton->setDisabled(false);
    }

    if (ui->ansBox->isChecked()) {
        CAvianNameSystemID::Type ansType = currentANSType();
        std::string typeData;
        bool hasData = false;
        if (ansType == CAvianNameSystemID::PROFILE) {
            ANSProfileData p;
            p.addr   = ui->ansCborAddrEdit->text().toStdString();
            p.name   = ui->ansCborNameEdit->text().toStdString();
            p.avatar = ui->ansCborAvatarEdit->text().toStdString();
            p.banner = ui->ansCborBannerEdit->text().toStdString();
            p.url    = ui->ansCborUrlEdit->text().toStdString();
            hasData = !(p.addr.empty() && p.name.empty() && p.avatar.empty() && p.banner.empty() && p.url.empty());
            if (!hasData) {
                showMessage(tr("Enter at least one CBOR field."));
                disableReissueButton();
                return;
            }
            typeData = ANS_CBOR::EncodeProfile(p);
        } else {
            hasData = !ui->ansText->text().isEmpty();
            if (hasData) typeData = ui->ansText->text().toStdString();
        }
        if (hasData) {
            std::string error;
            std::string formattedTypeData = CAvianNameSystemID::FormatTypeData(ansType, typeData, error);
            if (error != "") {
                if (ansType != CAvianNameSystemID::PROFILE)
                    ui->ansText->setStyleSheet("border: 2px solid red");
                showMessage(QString::fromStdString(error));
                disableReissueButton();
                return;
            }
            CAvianNameSystemID ans(ansType, formattedTypeData);
            if (!IsAvianNameSystemDeployed()) {
                showMessage(tr("ANS not deployed yet."));
                disableReissueButton();
                return;
            }
            if (!CAvianNameSystemID::IsValidID(ans.to_string())) {
                if (ansType != CAvianNameSystemID::PROFILE)
                    ui->ansText->setStyleSheet("border: 2px solid red");
                showMessage(tr("Invalid ANS data."));
                disableReissueButton();
                return;
            } else {
                if (asset->nHasANS && ans.to_string() == asset->strANSID) {
                    showMessage(tr("ANS data is unchanged."));
                    disableReissueButton();
                    return;
                }
                ui->ansText->setStyleSheet("");
                hideMessage();
                enableReissueButton();
            }
        }
    }

    if (fReissuingRestricted) {
        QString qVerifier = ui->lineEditVerifierString->text();
        std::string strVerifier = qVerifier.toStdString();

        std::string strippedVerifier = GetStrippedVerifierString(strVerifier);

        if (!strVerifier.empty()) {
            // A valid address must be given
            QString qAddress = ui->addressText->text();
            std::string strAddress = qAddress.toStdString();

            bool fHasQuantity = ui->quantitySpinBox->value() > 0;
            if (fHasQuantity && strAddress.empty()) {
                ui->addressText->setStyleSheet(STYLE_INVALID);
                showMessage(tr("Warning: Restricted Assets Issuance requires an address"));
                return;
            }

            if (fHasQuantity && !IsValidDestination(dest)) {
                ui->addressText->setStyleSheet(STYLE_INVALID);
                showMessage(tr("Warning: Invalid Avian address"));
                return;
            }

            // Check the verifier string
            std::string strError;
            ErrorReport errorReport;
            errorReport.type = ErrorReport::ErrorType::NotSetError;
            if (!ContextualCheckVerifierString(passets, strippedVerifier, strAddress, strError, &errorReport)) {
                ui->lineEditVerifierString->setStyleSheet(STYLE_INVALID);
                qDebug() << "Failing here 1";
                showInvalidVerifierStringMessage(QString::fromStdString(GetUserErrorString(errorReport)));
                return;
            } else {
                hideInvalidVerifierStringMessage();
            }
        } else {
            // In some cases, if the user. Fixes the addressText box staying red
            if (ui->quantitySpinBox->value() > 0)
                ui->addressText->setStyleSheet("");
        }
    }

    // Keep the button disabled if no changes have been made
    if ((!ui->ipfsBox->isChecked() || (ui->ipfsBox->isChecked() && ui->ipfsText->text().isEmpty())) && (!ui->ansBox->isChecked() || (ui->ansBox->isChecked() && ui->ansText->text().isEmpty())) && ui->reissuableBox->isChecked() && ui->quantitySpinBox->value() == 0 && ui->unitSpinBox->value() == asset->units && ui->lineEditVerifierString->text().isEmpty()) {
        hideMessage();
        return;
    }


    enableReissueButton();
    hideMessage();
}

void ReissueAssetDialog::disableAll()
{
    ui->quantitySpinBox->setDisabled(true);
    ui->addressText->setDisabled(true);
    ui->reissuableBox->setDisabled(true);
    ui->ipfsBox->setDisabled(true);
    ui->reissueAssetButton->setDisabled(true);
    ui->unitSpinBox->setDisabled(true);
    ui->lineEditVerifierString->setDisabled(true);

    asset->SetNull();
}

void ReissueAssetDialog::enableDataEntry()
{
    ui->quantitySpinBox->setDisabled(false);
    ui->addressText->setDisabled(false);
    ui->reissuableBox->setDisabled(false);
    ui->ipfsBox->setDisabled(false);
    ui->unitSpinBox->setDisabled(false);
    ui->lineEditVerifierString->setDisabled(false);
}

void ReissueAssetDialog::buildUpdatedData()
{
    // Get the display value for the asset quantity
    auto value = UniValue(UniValue::VNUM, ValueFromAmountString(asset->nAmount, asset->units));

    double newValue = value.get_real() + ui->quantitySpinBox->value();

    std::stringstream ss;
    ss.precision(asset->units);
    ss << std::fixed << newValue;

    QString reissuable = ui->reissuableBox->isChecked() ? tr("Yes") : tr("No");
    QString name = formatBlack.arg(tr("Name"), ":", QString::fromStdString(asset->strName)) + "\n";

    QString quantity;
    if (ui->quantitySpinBox->value() > 0)
        quantity = formatGreen.arg(tr("Total Quantity"), ":", QString::fromStdString(ss.str())) + "\n";
    else
        quantity = formatBlack.arg(tr("Total Quantity"), ":", QString::fromStdString(ss.str())) + "\n";

    QString units;
    if (ui->unitSpinBox->value() != asset->units)
        units = formatGreen.arg(tr("Units"), ":", QString::number(ui->unitSpinBox->value())) + "\n";
    else
        units = formatBlack.arg(tr("Units"), ":", QString::number(ui->unitSpinBox->value())) + "\n";

    QString reissue;
    if (ui->reissuableBox->isChecked())
        reissue = formatBlack.arg(tr("Can Reisssue"), ":", reissuable) + "\n";
    else
        reissue = formatGreen.arg(tr("Can Reisssue"), ":", reissuable) + "\n";

    QString ipfs;

    if (asset->nHasIPFS && (!ui->ipfsBox->isChecked() || (ui->ipfsBox->isChecked() && ui->ipfsText->text().isEmpty()))) {
        QString qstr = QString::fromStdString(EncodeAssetData(asset->strIPFSHash));
        if (qstr.size() == 46) {
            ipfs = formatBlack.arg(tr("IPFS Hash"), ":", qstr) + "\n";
        } else if (qstr.size() == 64) {
            ipfs = formatBlack.arg(tr("Txid Hash"), ":", qstr) + "\n";
        }
    } else if (ui->ipfsBox->isChecked() && !ui->ipfsText->text().isEmpty()) {
        QString qstr = ui->ipfsText->text();
        if (qstr.size() == 46) {
            ipfs = formatGreen.arg(tr("IPFS Hash"), ":", qstr) + "\n";
        } else if (qstr.size() == 64) {
            ipfs = formatGreen.arg(tr("Txid Hash"), ":", qstr) + "\n";
        }
    }

    QString ansID;

    if (asset->nHasANS && (!ui->ansBox->isChecked() || (ui->ansBox->isChecked() && ui->ansText->text().isEmpty() && !ui->ansCborWidget->isVisible()))) {
        QString qstr = QString::fromStdString(asset->strANSID);
        ansID = formatBlack.arg(tr("ANS ID"), ":", qstr) + "\n";
    } else if (ui->ansBox->isChecked()) {
        CAvianNameSystemID::Type ansType = currentANSType();
        std::string typeData;
        bool hasData = false;
        if (ansType == CAvianNameSystemID::PROFILE) {
            ANSProfileData p;
            p.addr   = ui->ansCborAddrEdit->text().toStdString();
            p.name   = ui->ansCborNameEdit->text().toStdString();
            p.avatar = ui->ansCborAvatarEdit->text().toStdString();
            p.banner = ui->ansCborBannerEdit->text().toStdString();
            p.url    = ui->ansCborUrlEdit->text().toStdString();
            hasData = !(p.addr.empty() && p.name.empty() && p.avatar.empty() && p.banner.empty() && p.url.empty());
            if (hasData) typeData = ANS_CBOR::EncodeProfile(p);
        } else {
            hasData = !ui->ansText->text().isEmpty();
            if (hasData) typeData = ui->ansText->text().toStdString();
        }
        if (hasData) {
            std::string error;
            std::string formattedTypeData = CAvianNameSystemID::FormatTypeData(ansType, typeData, error);
            if (error.empty()) {
                CAvianNameSystemID ansData(ansType, formattedTypeData);
                QString qstr = QString::fromStdString(ansData.to_string());
                ansID = formatGreen.arg(tr("ANS ID"), ":", qstr) + "\n";
            }
        }
    }

    QString verifierString;
    if (!ui->lineEditVerifierString->isHidden()) {
        if (!ui->lineEditVerifierString->text().isEmpty()) {
            QString qstr = ui->lineEditVerifierString->text();
            verifierString = formatGreen.arg(tr("Verifier String"), ":", qstr) + "\n";
        } else {
            CNullAssetTxVerifierString verifier;
            if (passets->GetAssetVerifierStringIfExists(ui->comboBox->currentText().toStdString(), verifier)) {
                verifierString = formatBlack.arg(tr("Current Verifier String"), ":", QString::fromStdString(verifier.verifier_string)) + "\n";
            } else {
                verifierString = "No verifier string found";
            }
        }
    }


    ui->updatedAssetData->clear();
    ui->updatedAssetData->append(name);
    ui->updatedAssetData->append(quantity);
    ui->updatedAssetData->append(units);
    ui->updatedAssetData->append(reissue);
    if (!ipfs.isEmpty())
        ui->updatedAssetData->append(ipfs);
    if (!ansID.isEmpty())
        ui->updatedAssetData->append(ansID);
    if (!verifierString.isEmpty())
        ui->updatedAssetData->append(verifierString);
    ui->updatedAssetData->show();
    ui->updatedAssetData->setFixedHeight(ui->updatedAssetData->document()->size().height());
}

void ReissueAssetDialog::setDisplayedDataToNone()
{
    ui->currentAssetData->clear();
    ui->updatedAssetData->clear();
    ui->currentAssetData->setText(tr("Please select a asset from the menu to display the assets current settings"));
    ui->updatedAssetData->setText(tr("Please select a asset from the menu to display the assets updated settings"));
}

/** SLOTS */
void ReissueAssetDialog::onAssetSelected(int index)
{
    // Only display asset information when as asset is clicked. The first index is a PlaceHolder
    if (index > 0) {
        // A verifier string typed for the asset selected before is not carried over
        // to this one: it would go into this asset's transaction.
        {
            const QSignalBlocker blocker{ui->lineEditVerifierString};
            ui->lineEditVerifierString->clear();
        }
        enableDataEntry();
        ui->currentAssetData->show();
        QString qstr_name = ui->comboBox->currentText();

        // cs_main for the lookups only. The fields filled below emit signals, and a handler
        // that takes the wallet's lock under cs_main has the two in the wrong order.
        const bool fRestrictedAssetSelected = IsAssetNameAnRestricted(qstr_name.toStdString());
        CNullAssetTxVerifierString verifier;
        bool have_verifier{false};
        bool have_metadata{false};
        {
            LOCK(cs_main);
            have_metadata = GetCurrentAssetCache()->GetAssetMetaDataIfExists(qstr_name.toStdString(), *asset);
            if (have_metadata && fRestrictedAssetSelected) have_verifier = passets->GetAssetVerifierStringIfExists(qstr_name.toStdString(), verifier);
        }
        // Get the asset data
        if (!have_metadata) {
            CheckFormState();
            disableAll();
            asset->SetNull();
            ui->currentAssetData->hide();
            ui->currentAssetData->clear();
            return;
        }

        if (fRestrictedAssetSelected) {
            restrictedAssetSelected();
        } else {
            restrictedAssetUnselected();
        }

        // Get the display value for the asset quantity
        auto value = UniValue(UniValue::VNUM, ValueFromAmountString(asset->nAmount, asset->units));
        std::stringstream ss;
        ss.precision(asset->units);
        ss << std::fixed << value.get_real();

        ui->unitSpinBox->setMinimum(asset->units);
        ui->unitSpinBox->setValue(asset->units);

        if (asset->units == MAX_UNIT) {
            ui->unitSpinBox->setDisabled(true);
        }

        ui->quantitySpinBox->setMaximum(21000000000 - value.get_real());

        ui->currentAssetData->clear();
        // Create the QString to display to the user
        QString name = formatBlack.arg(tr("Name"), ":", QString::fromStdString(asset->strName)) + "\n";
        QString quantity = formatBlack.arg(tr("Current Quantity"), ":", QString::fromStdString(ss.str())) + "\n";
        QString units = formatBlack.arg(tr("Current Units"), ":", QString::number(ui->unitSpinBox->value()));
        QString reissue = formatBlack.arg(tr("Can Reissue"), ":", asset->nReissuable ? tr("Yes") : tr("No")) + "\n";

        QString assetdatahash = "";
        if (asset->nHasIPFS) {
            QString qstr = QString::fromStdString(EncodeAssetData(asset->strIPFSHash));
            if (qstr.size() == 46) {
                assetdatahash = formatBlack.arg(tr("IPFS Hash"), ":", qstr) + "\n";
            } else if (qstr.size() == 64) {
                assetdatahash = formatBlack.arg(tr("Txid Hash"), ":", qstr) + "\n";
            } else {
                assetdatahash = formatBlack.arg(tr("Unknown data hash type"), ":", qstr) + "\n";
            }
        }

        QString assetdataANS = "";
        if (asset->nHasANS) {
            if (CAvianNameSystemID::IsValidID(asset->strANSID)) {
                CAvianNameSystemID ansObj(asset->strANSID);
                QString typeStr = QString::fromStdString(CAvianNameSystemID::enum_to_string(ansObj.type()).first);
                assetdataANS = formatBlack.arg(tr("ANS Type"), ":", typeStr) + "\n";
                if (ansObj.type() == CAvianNameSystemID::ADDR) {
                    assetdataANS += formatBlack.arg(tr("ANS Address"), ":", QString::fromStdString(ansObj.addr())) + "\n";
                } else if (ansObj.type() == CAvianNameSystemID::PROFILE) {
                    const ANSProfileData& pd = ansObj.profile();
                    if (!pd.addr.empty())
                        assetdataANS += formatBlack.arg(tr("Payment Address"), ":", QString::fromStdString(pd.addr)) + "\n";
                    if (!pd.name.empty())
                        assetdataANS += formatBlack.arg(tr("Display Name"), ":", QString::fromStdString(pd.name)) + "\n";
                    if (!pd.url.empty())
                        assetdataANS += formatBlack.arg(tr("URL"), ":", QString::fromStdString(pd.url)) + "\n";
                    if (!pd.avatar.empty() && !pd.avatar_binary)
                        assetdataANS += formatBlack.arg(tr("Avatar"), ":", QString::fromStdString(pd.avatar)) + "\n";
                }
            } else {
                assetdataANS = formatBlack.arg(tr("ANS ID"), ":", QString::fromStdString(asset->strANSID)) + "\n";
            }
        }

        QString verifierString = "";

        if (fRestrictedAssetSelected) {
            if (have_verifier) {
                verifierString = formatBlack.arg(tr("Current Verifier String"), ":", QString::fromStdString(verifier.verifier_string)) + "\n";
            } else {
                verifierString = "No verifier string found";
            }
        }

        ui->currentAssetData->append(name);
        ui->currentAssetData->append(quantity);
        ui->currentAssetData->append(units);
        ui->currentAssetData->append(reissue);
        if (asset->nHasIPFS)
            ui->currentAssetData->append(assetdatahash);
        if (asset->nHasANS)
            ui->currentAssetData->append(assetdataANS);
        if (fRestrictedAssetSelected)
            ui->currentAssetData->append(verifierString);
        ui->currentAssetData->setFixedHeight(ui->currentAssetData->document()->size().height());

        buildUpdatedData();

        // Show/hide the ANS checkbox based on whether the asset is ANS-eligible (AIP-0009/AIP-0010)
        if (IsAvianNameSystemDeployed()) {
            const std::string& domain = CAvianNameSystemID::domain;
            std::string assetNameStr = qstr_name.toStdString();
            bool endsWithAVN = assetNameStr.size() > domain.size() &&
                               assetNameStr.substr(assetNameStr.size() - domain.size()) == domain;
            // AIP-0010: sub-asset of a .AVN name (e.g. BOB.AVN/BTC)
            bool isAVNSubAsset = false;
            if (!endsWithAVN) {
                size_t pos = assetNameStr.find(domain);
                if (pos != std::string::npos) {
                    size_t endPos = pos + domain.size();
                    isAVNSubAsset = endPos < assetNameStr.size() && assetNameStr[endPos] == '/';
                }
            }
            if (endsWithAVN) {
                setANSSubMode(false);
                ui->ansBox->show();
                ui->ansBox->setDisabled(false);
                // ANS assets must remain qty=1, units=0 — lock both fields
                ui->quantitySpinBox->setValue(0);
                ui->quantitySpinBox->setDisabled(true);
                ui->unitSpinBox->setDisabled(true);
                // ANS assets must stay reissuable so future profile updates are possible
                if (asset->nReissuable) {
                    ui->reissuableBox->setChecked(true);
                    ui->reissuableBox->setDisabled(true);
                } else {
                    // Asset was created non-reissuable — reflect reality and block submission
                    ui->reissuableBox->setChecked(false);
                    ui->reissuableBox->setDisabled(true);
                    showMessage(tr("This ANS asset was created as non-reissuable and cannot be updated."));
                    disableReissueButton();
                }
                // Clear all ANS fields first so previous selection doesn't bleed through
                ui->ansText->clear();
                ui->ansCborAddrEdit->clear();
                ui->ansCborNameEdit->clear();
                ui->ansCborAvatarEdit->clear();
                ui->ansCborBannerEdit->clear();
                ui->ansCborUrlEdit->clear();
                // Pre-populate ANS fields from the existing record so no values are lost
                if (asset->nHasANS && !asset->strANSID.empty() && CAvianNameSystemID::IsValidID(asset->strANSID)) {
                    CAvianNameSystemID ansObj(asset->strANSID);
                    int typeIdx = (ansObj.type() == CAvianNameSystemID::ADDR) ? 0 : 1;
                    ui->ansType->setCurrentIndex(typeIdx);
                    if (ansObj.type() == CAvianNameSystemID::ADDR) {
                        ui->ansText->setText(QString::fromStdString(ansObj.addr()));
                    } else { // PROFILE
                        const ANSProfileData& pd = ansObj.profile();
                        ui->ansCborAddrEdit->setText(QString::fromStdString(pd.addr));
                        ui->ansCborNameEdit->setText(QString::fromStdString(pd.name));
                        ui->ansCborAvatarEdit->setText(QString::fromStdString(pd.avatar_binary ? "" : pd.avatar));
                        ui->ansCborBannerEdit->setText(QString::fromStdString(pd.banner_binary ? "" : pd.banner));
                        ui->ansCborUrlEdit->setText(QString::fromStdString(pd.url));
                    }
                }
                if (!ui->ansBox->isChecked())
                    ui->ansBox->setChecked(true);
                toggleANSText();
            } else if (isAVNSubAsset) {
                // AIP-0010: sub-asset of a .AVN name — XADDR mode only
                setANSSubMode(true);
                ui->ansBox->show();
                ui->ansBox->setDisabled(false);
                // Clear fields first
                ui->ansText->clear();
                // Pre-populate XADDR field from existing record
                if (asset->nHasANS && !asset->strANSID.empty() && CAvianNameSystemID::IsValidID(asset->strANSID)) {
                    CAvianNameSystemID ansObj(asset->strANSID);
                    if (ansObj.type() == CAvianNameSystemID::XADDR) {
                        ui->ansType->setCurrentIndex(0);
                        ui->ansText->setText(QString::fromStdString(ansObj.addr()));
                    }
                }
                if (!ui->ansBox->isChecked())
                    ui->ansBox->setChecked(true);
                toggleANSText();
            } else {
                setANSSubMode(false);
                if (ui->ansBox->isChecked()) {
                    ui->ansBox->setChecked(false);
                    toggleANSText();
                }
                ui->ansBox->hide();
                ui->reissuableBox->setDisabled(false);
            }
        }

        CheckFormState();
    } else {
        disableAll();
        asset->SetNull();
        setDisplayedDataToNone();
    }
}

void ReissueAssetDialog::onQuantityChanged(double qty)
{
    buildUpdatedData();
    CheckFormState();
}

void ReissueAssetDialog::onIPFSStateChanged()
{
    toggleIPFSText();
}

void ReissueAssetDialog::onANSStateChanged()
{
    toggleANSText();
}

void ReissueAssetDialog::onVerifierStringChanged(QString verifier)
{
    buildUpdatedData();
    CheckFormState();
}

bool ReissueAssetDialog::checkIPFSHash(QString hash)
{
    if (!hash.isEmpty()) {
        if (!AreMessagesDeployed()) {
            if (hash.length() > 46) {
                showMessage(tr("Only IPFS Hashes allowed until messaging is activated"));
                disableReissueButton();
                return false;
            }
        }

        std::string error;
        if (!CheckEncoded(DecodeAssetData(hash.toStdString()), error)) {
            ui->ipfsText->setStyleSheet(STYLE_INVALID);
            showMessage(tr("IPFS/Txid Hash must start with 'Qm' and be 46 characters or Txid Hash must have 64 hex characters"));
            disableReissueButton();
            return false;
        } else if (hash.size() != 46 && hash.size() != 64) {
            ui->ipfsText->setStyleSheet(STYLE_INVALID);
            showMessage(tr("IPFS/Txid Hash must have size of 46 characters, or 64 hex characters"));
            disableReissueButton();
            return false;
        } else if (DecodeAssetData(ui->ipfsText->text().toStdString()).empty()) {
            ui->ipfsText->setStyleSheet(STYLE_INVALID);
            showMessage(tr("IPFS/Txid hash is not valid. Please use a valid IPFS/Txid hash"));
            disableReissueButton();
            return false;
        }
    }

    // No problems where found with the hash, reset the border, and hide the messages.
    hideMessage();
    ui->ipfsText->setStyleSheet("");

    return true;
}

void ReissueAssetDialog::onIPFSHashChanged(QString hash)
{
    if (checkIPFSHash(hash))
        CheckFormState();

    buildUpdatedData();
}

void ReissueAssetDialog::onANSDataChanged(QString data)
{
    CheckFormState();
    buildUpdatedData();
}

void ReissueAssetDialog::onANSTypeChanged(int index)
{
    CAvianNameSystemID::Type type = currentANSType();
    if (type == CAvianNameSystemID::PROFILE) {
        ui->ansText->setDisabled(true);
        ui->ansText->clear();
        ui->ansCborWidget->setDisabled(false);
        ui->ansCborWidget->show();
    } else {
        ui->ansText->setPlaceholderText(QString::fromStdString(CAvianNameSystemID::enum_to_string(type).second));
        ui->ansText->clear();
        ui->ansText->setDisabled(false);
        ui->ansCborWidget->setDisabled(true);
        ui->ansCborWidget->hide();
    }

    buildUpdatedData();
}

void ReissueAssetDialog::openIpfsBrowser()
{
    QString ipfshash = ui->ipfsText->text();
    QString ipfsbrowser = QString("https://ipfs.io/ipfs/%s");

    // If the ipfs hash isn't there or doesn't start with Qm, disable the action item
    if (ipfshash.size() > 0 && ipfshash.indexOf("Qm") == 0 && ipfsbrowser.indexOf("http") == 0) {
        QUrl ipfsurl = QUrl::fromUserInput(ipfsbrowser.replace("%s", ipfshash));

        // Create the box with everything.
        if (QMessageBox::Yes == QMessageBox::question(this,
                                    tr("Open IPFS content?"),
                                    tr("Open the following IPFS content in your default browser?\n") + ipfsurl.toString()))
            QDesktopServices::openUrl(ipfsurl);
    }
}

void ReissueAssetDialog::onAddressEditingFinished()
{
    const QString text = ui->addressText->text().trimmed();
    const std::string& domain = CAvianNameSystemID::domain; // ".AVN"
    const QString domainQ = QString::fromStdString(domain);
    if (!text.toUpper().endsWith(domainQ) || text.length() <= (int)domain.size())
        return;
    if (!passets)
        return;

    // cs_main for the lookup only, not while the address field is set
    std::string resolvedAddr;
    {
        LOCK(cs_main);

        const std::string assetName = text.toUpper().toStdString();
        CNewAsset resolvedAsset;
        if (!passets->GetAssetMetaDataIfExists(assetName, resolvedAsset))
            return;

        if (IsAvianNameSystemDeployed() && resolvedAsset.nHasANS && !resolvedAsset.strANSID.empty()) {
            CAvianNameSystemID ansID(resolvedAsset.strANSID);
            if (ansID.type() == CAvianNameSystemID::ADDR)
                resolvedAddr = ansID.addr();
            else if (ansID.type() == CAvianNameSystemID::PROFILE && !ansID.profile().addr.empty())
                resolvedAddr = ansID.profile().addr;
        }

        // Fallback: use owner token holder address
        if (resolvedAddr.empty() && fAssetIndex && passetsdb) {
            std::string ownerToken = assetName + "!";
            std::vector<std::pair<std::string, CAmount>> ownerAddrs;
            int dbTotal = 0;
            if (passetsdb->AssetAddressDir(ownerAddrs, dbTotal, false, ownerToken, 1, 0) && !ownerAddrs.empty())
                resolvedAddr = ownerAddrs[0].first;
        }
    }

    if (resolvedAddr.empty())
        return;

    ui->addressText->setText(QString::fromStdString(resolvedAddr));
}

void ReissueAssetDialog::onAddressNameChanged(QString address)
{
    const CTxDestination dest = DecodeDestination(address.toStdString());

    if (address.isEmpty()) // Nothing entered
    {
        hideMessage();
        ui->addressText->setStyleSheet("");
        CheckFormState();
    } else if (!IsValidDestination(dest)) // Invalid address
    {
        ui->addressText->setStyleSheet("border: 1px solid red");
        CheckFormState();
    } else // Valid address
    {
        hideMessage();
        ui->addressText->setStyleSheet("");
        CheckFormState();
    }
}

void ReissueAssetDialog::onReissueAssetClicked()
{
    if (!model || !asset) {
        return;
    }

    // As on the Send and Transfer Assets pages: a wallet still syncing may not know its coins
    if (model->node().isInitialBlockDownload()) {
        GUIUtil::SyncWarningMessage syncWarning(this);
        if (!syncWarning.showTransactionSyncWarningMessage()) return;
    }

    WalletModel::UnlockContext ctx(model->requestUnlock());
    if (!ctx.isValid()) {
        // Unlock wallet was cancelled
        return;
    }

    QString address;
    if (ui->addressText->text().isEmpty()) {
        address = model->getAddressTableModel()->addRow(AddressTableModel::Receive, "", "", OutputType::LEGACY);
    } else {
        address = ui->addressText->text();
    }

    QString name = ui->comboBox->currentText();
    CAmount quantity = ui->quantitySpinBox->value() * COIN;
    bool reissuable = ui->reissuableBox->isChecked();
    bool hasIPFS = ui->ipfsBox->isChecked() && !ui->ipfsText->text().isEmpty();
    CAvianNameSystemID::Type ansType = currentANSType();
    bool hasANS = false;
    if (ui->ansBox->isChecked()) {
        if (ansType == CAvianNameSystemID::PROFILE) {
            hasANS = !ui->ansCborAddrEdit->text().isEmpty() || !ui->ansCborNameEdit->text().isEmpty() ||
                     !ui->ansCborAvatarEdit->text().isEmpty() || !ui->ansCborBannerEdit->text().isEmpty() ||
                     !ui->ansCborUrlEdit->text().isEmpty();
        } else {
            hasANS = !ui->ansText->text().isEmpty();
        }
    }

    int unit = ui->unitSpinBox->value();
    if (unit == asset->units)
        unit = -1;

    // Always use a CCoinControl instance, use the CoinControlDialog instance if CoinControl has been enabled
    wallet::CCoinControl ctrl;
    if (model->getOptionsModel()->getCoinControlFeatures())
        ctrl = (*m_coin_control);

    // If the user has pre-selected inputs via coin control but they are insufficient,
    // reject early before attempting to build the transaction.
    if (ctrl.HasSelected() && ui->labelCoinControlInsuffFunds->isVisible()) {
        QMessageBox::critical(this, tr("Insufficient funds"), tr("The selected inputs do not cover the reissue burn fee. Please select more inputs or clear coin control."));
        return;
    }

    updateCoinControlState(ctrl);

    std::string ipfsDecoded = "";
    if (hasIPFS) {
        ipfsDecoded = DecodeAssetData(ui->ipfsText->text().toStdString());
    }

    std::string ansDecoded = "";
    if (hasANS) {
        std::string error;
        std::string formattedTypeData;
        std::string typeData;
        if (ansType == CAvianNameSystemID::PROFILE) {
            ANSProfileData p;
            p.addr   = ui->ansCborAddrEdit->text().toStdString();
            p.name   = ui->ansCborNameEdit->text().toStdString();
            p.avatar = ui->ansCborAvatarEdit->text().toStdString();
            p.banner = ui->ansCborBannerEdit->text().toStdString();
            p.url    = ui->ansCborUrlEdit->text().toStdString();
            typeData = ANS_CBOR::EncodeProfile(p);
        } else {
            typeData = ui->ansText->text().toStdString();
        }
        formattedTypeData = CAvianNameSystemID::FormatTypeData(ansType, typeData, error);
        CAvianNameSystemID ansID(ansType, formattedTypeData);
        ansDecoded = ansID.to_string();

        // Only warn when the asset is non-reissuable — the ANS data will be permanent with no way to update it
        if (!reissuable)
            QMessageBox::critical(this, "ANS Warning", tr("Storing data using the Avian Name System will forever stay in the blockchain. You can edit the ANS ID only if the asset is reissueable.") + QString("\n\nANS ID: ") + QString::fromStdString(ansDecoded), QMessageBox::Ok, QMessageBox::Ok);
    }

    CReissueAsset reissueAsset(name.toStdString(), quantity, unit, reissuable ? 1 : 0, ipfsDecoded, ansDecoded);

    CTransactionRef txRef;
    std::pair<int, std::string> error;
    CAmount nFeeRequired;

    std::string verifier_string = "";
    if (IsAssetNameAnRestricted(name.toStdString())) {
        verifier_string = ui->lineEditVerifierString->text().toStdString();
        std::string stripped = GetStrippedVerifierString(verifier_string);
        verifier_string = stripped;
    }

    wallet::CWallet* pwallet = model->wallet().wallet();
    if (!pwallet) {
        showMessage(tr("Wallet not available."));
        return;
    }

    // Create the transaction
    {
        LOCK(pwallet->cs_wallet);
        if (!wallet::CreateReissueAssetTransaction(*pwallet, ctrl, reissueAsset, address.toStdString(), error, txRef, nFeeRequired, verifier_string.empty() ? nullptr : &verifier_string)) {
            showMessage("Invalid: " + QString::fromStdString(error.second));
            return;
        }
    }

    std::string strError = "";
    if (!WITH_LOCK(cs_main, return ContextualCheckReissueAsset(passets, reissueAsset, strError, *txRef))) {
        showMessage("Invalid: " + QString::fromStdString(strError));
        return;
    }

    // Format confirmation message
    QStringList formatted;

    // generate bold amount string
    QString burnAmt = "<b>" + QString::fromStdString(ValueFromAmountString(GetReissueAssetBurnAmount(), 8)) + " AVN";
    burnAmt.append("</b>");
    // generate monospace address string
    QString addressburn = "<span style='font-family: monospace;'>" + QString::fromStdString(GetBurnAddress(AssetType::REISSUE));
    addressburn.append("</span>");

    QString recipientElement1;
    recipientElement1 = tr("%1 to %2").arg(burnAmt, addressburn);
    formatted.append(recipientElement1);

    // generate the bold asset amount
    QString assetAmount = "<b>" + QString::fromStdString(ValueFromAmountString(reissueAsset.nAmount, 8)) + " " + QString::fromStdString(reissueAsset.strName);
    assetAmount.append("</b>");

    // generate the monospace address string
    QString assetAddress = "<span style='font-family: monospace;'>" + address;
    assetAddress.append("</span>");

    QString recipientElement2;
    recipientElement2 = tr("%1 to %2").arg(assetAmount, assetAddress);
    formatted.append(recipientElement2);

    // The verifier string decides who may hold the asset: show the one being set
    if (!verifier_string.empty()) {
        formatted.append(tr("Verifier string set to %1").arg("<b>" + GUIUtil::HtmlEscape(verifier_string) + "</b>"));
    }

    QString questionString = tr("Are you sure you want to send?");
    questionString.append("<br /><br />%1");

    if (nFeeRequired > 0) {
        // append fee string if a fee is required
        questionString.append("<hr /><span style='color:#aa0000;'>");
        questionString.append(BitcoinUnits::formatHtmlWithUnit(model->getOptionsModel()->getDisplayUnit(), nFeeRequired));
        questionString.append("</span> ");
        questionString.append(tr("added as transaction fee"));
    }

    // add total amount in all subdivision units
    questionString.append("<hr />");
    CAmount totalAmount = GetReissueAssetBurnAmount() + nFeeRequired;
    QStringList alternativeUnits;
    for (const BitcoinUnit& u : BitcoinUnits::availableUnits()) {
        if (u != model->getOptionsModel()->getDisplayUnit())
            alternativeUnits.append(BitcoinUnits::formatHtmlWithUnit(u, totalAmount));
    }
    questionString.append(tr("Total Amount %1")
            .arg(BitcoinUnits::formatHtmlWithUnit(model->getOptionsModel()->getDisplayUnit(), totalAmount)));
    questionString.append(QString("<span style='font-size:10pt;font-weight:normal;'><br />(=%2)</span>")
            .arg(alternativeUnits.join(" " + tr("or") + "<br />")));

    SendConfirmationDialog confirmationDialog(tr("Confirm reissue assets"),
        questionString.arg(formatted.join("<br />")), "", "", SEND_CONFIRM_DELAY, /*enable_send=*/!model->wallet().privateKeysDisabled(), /*always_show_unsigned=*/true, this);
    confirmationDialog.exec();
    QMessageBox::StandardButton retval = (QMessageBox::StandardButton)confirmationDialog.result();

    if (retval == QMessageBox::Save) {
        // "Create Unsigned" clicked — export as PSBT
        CMutableTransaction mtx = CMutableTransaction{*txRef};
        // Strip scriptSigs and scriptWitnesses — PSBT format requires unsigned tx
        for (CTxIn& txin : mtx.vin) {
            txin.scriptSig.clear();
            txin.scriptWitness.SetNull();
        }
        PartiallySignedTransaction psbtx(mtx);
        bool complete = false;
        const auto err{model->wallet().fillPSBT(std::nullopt, /*sign=*/false, /*bip32derivs=*/true, /*n_signed=*/nullptr, psbtx, complete)};
        if (err) {
            showMessage(tr("Failed to create PSBT"));
            return;
        }
        DataStream ssTx{};
        ssTx << psbtx;
        GUIUtil::setClipboard(EncodeBase64(ssTx.str()).c_str());
        QMessageBox msgBox(this);
        msgBox.setText(tr("Unsigned Transaction", "PSBT copied"));
        msgBox.setInformativeText(tr("The PSBT has been copied to the clipboard. You can also save it."));
        msgBox.setStandardButtons(QMessageBox::Save | QMessageBox::Discard);
        msgBox.setDefaultButton(QMessageBox::Discard);
        switch (msgBox.exec()) {
        case QMessageBox::Save: {
            QString selectedFilter;
            QString filename = GUIUtil::getSaveFileName(this,
                tr("Save Transaction Data"), QString::fromStdString(reissueAsset.strName) + ".psbt",
                tr("Partially Signed Transaction (Binary)") + QLatin1String(" (*.psbt)"), &selectedFilter);
            if (!filename.isEmpty()) {
                std::ofstream out{filename.toLocal8Bit().data(), std::ofstream::out | std::ofstream::binary};
                out << ssTx.str();
                out.close();
            }
            break;
        }
        case QMessageBox::Discard:
            break;
        }
    } else {
        if (retval != QMessageBox::Yes) {
            return;
        }

        // Create the transaction and broadcast it
        std::string txid;
        {
            if (!wallet::SendAssetTransaction(*pwallet, txRef, error, txid)) {
                showMessage("Invalid: " + QString::fromStdString(error.second));
            } else {
                QMessageBox msgBox;
                QPushButton* copyButton = msgBox.addButton(tr("Copy"), QMessageBox::ActionRole);
                copyButton->disconnect();
                connect(copyButton, &QPushButton::clicked, this, [=]() {
                    QClipboard* p_Clipboard = QApplication::clipboard();
                    p_Clipboard->setText(QString::fromStdString(txid), QClipboard::Mode::Clipboard);

                    QMessageBox copiedBox;
                    copiedBox.setText(tr("Transaction ID Copied"));
                    copiedBox.exec();
                });

                QPushButton* okayButton = msgBox.addButton(QMessageBox::Ok);
                msgBox.setText(tr("Asset transaction sent to network:"));
                msgBox.setInformativeText(QString::fromStdString(txid));
                msgBox.exec();

                if (msgBox.clickedButton() == okayButton) {
                    clear();

                    (*m_coin_control).UnSelectAll();
                    coinControlUpdateLabels();
                }
            }
        }
    }
}

void ReissueAssetDialog::onReissueBoxChanged()
{
    if (!ui->reissuableBox->isChecked()) {
        ui->reissueWarningLabel->setText("Warning: Once this asset is reissued with the reissuable flag set to false. It won't be able to be reissued in the future");
        ui->reissueWarningLabel->setStyleSheet("color: red");
        ui->reissueWarningLabel->show();
    } else {
        ui->reissueWarningLabel->hide();
    }

    buildUpdatedData();

    CheckFormState();
}

void ReissueAssetDialog::updateCoinControlState(wallet::CCoinControl& ctrl)
{
    if (ui->radioCustomFee->isChecked()) {
        ctrl.m_feerate = CFeeRate(ui->customFee->value());
    } else {
        ctrl.m_feerate.reset();
    }
    // Avoid using global defaults when sending money from the GUI
    // Either custom fee will be used or if not selected, the confirmation target from dropdown box
    ctrl.m_confirm_target = getConfTargetForIndex(ui->confTargetSelector->currentIndex());
    //    ctrl.signalRbf = ui->optInRBF->isChecked();
}

void ReissueAssetDialog::updateSmartFeeLabel()
{
    if (!model || !model->getOptionsModel())
        return;

    wallet::CCoinControl coin_control;
    updateCoinControlState(coin_control);
    coin_control.m_feerate.reset(); // Explicitly use only fee estimation rate for smart fee labels
    int returned_target;
    FeeReason reason;
    CFeeRate feeRate = CFeeRate(model->wallet().getMinimumFee(1000, coin_control, &returned_target, &reason));

    ui->labelSmartFee->setText(BitcoinUnits::formatWithUnit(model->getOptionsModel()->getDisplayUnit(), feeRate.GetFeePerK()) + "/kB");

    if (reason == FeeReason::FALLBACK) {
        ui->labelSmartFee2->show();
        ui->labelFeeEstimation->setText("");
        ui->fallbackFeeWarningLabel->setVisible(true);
        int lightness = ui->fallbackFeeWarningLabel->palette().color(QPalette::WindowText).lightness();
        QColor warning_colour(255 - (lightness / 5), 176 - (lightness / 3), 48 - (lightness / 14));
        ui->fallbackFeeWarningLabel->setStyleSheet("QLabel { color: " + warning_colour.name() + "; }");
        ui->fallbackFeeWarningLabel->setIndent(QFontMetrics(ui->fallbackFeeWarningLabel->font()).horizontalAdvance("x"));
    } else {
        ui->labelSmartFee2->hide();
        ui->labelFeeEstimation->setText(tr("Estimated to begin confirmation within %n block(s).", "", returned_target));
        ui->fallbackFeeWarningLabel->setVisible(false);
    }

    updateFeeMinimizedLabel();
}

// Coin Control: copy label "Quantity" to clipboard
void ReissueAssetDialog::coinControlClipboardQuantity()
{
    GUIUtil::setClipboard(ui->labelCoinControlQuantity->text());
}

// Coin Control: copy label "Amount" to clipboard
void ReissueAssetDialog::coinControlClipboardAmount()
{
    GUIUtil::setClipboard(ui->labelCoinControlAmount->text().left(ui->labelCoinControlAmount->text().indexOf(" ")));
}

// Coin Control: copy label "Fee" to clipboard
void ReissueAssetDialog::coinControlClipboardFee()
{
    GUIUtil::setClipboard(ui->labelCoinControlFee->text().left(ui->labelCoinControlFee->text().indexOf(" ")).replace(ASYMP_UTF8, ""));
}

// Coin Control: copy label "After fee" to clipboard
void ReissueAssetDialog::coinControlClipboardAfterFee()
{
    GUIUtil::setClipboard(ui->labelCoinControlAfterFee->text().left(ui->labelCoinControlAfterFee->text().indexOf(" ")).replace(ASYMP_UTF8, ""));
}

// Coin Control: copy label "Bytes" to clipboard
void ReissueAssetDialog::coinControlClipboardBytes()
{
    GUIUtil::setClipboard(ui->labelCoinControlBytes->text().replace(ASYMP_UTF8, ""));
}

// Coin Control: copy label "Dust" to clipboard
void ReissueAssetDialog::coinControlClipboardLowOutput()
{
    GUIUtil::setClipboard(ui->labelCoinControlLowOutput->text());
}

// Coin Control: copy label "Change" to clipboard
void ReissueAssetDialog::coinControlClipboardChange()
{
    GUIUtil::setClipboard(ui->labelCoinControlChange->text().left(ui->labelCoinControlChange->text().indexOf(" ")).replace(ASYMP_UTF8, ""));
}

// Coin Control: settings menu - coin control enabled/disabled by user
void ReissueAssetDialog::coinControlFeatureChanged(bool checked)
{
    ui->frameCoinControl->setVisible(checked);
    ui->addressText->setVisible(checked);
    ui->addressLabel->setVisible(checked);

    if (!checked && model) // coin control features disabled
        (*m_coin_control) = wallet::CCoinControl(); // reset coin control

    coinControlUpdateLabels();
}

// Coin Control: settings menu - coin control enabled/disabled by user
void ReissueAssetDialog::feeControlFeatureChanged(bool checked)
{
    ui->frameFee->setVisible(checked);
}

// Coin Control: button inputs -> show actual coin control dialog
void ReissueAssetDialog::coinControlButtonClicked()
{
    CoinControlDialog dlg((*m_coin_control), model, platformStyle);
    dlg.exec();
    coinControlUpdateLabels();
}

// Coin Control: checkbox custom change address
void ReissueAssetDialog::coinControlChangeChecked(int state)
{
    if (state == Qt::Unchecked) {
        (*m_coin_control).destChange = CNoDestination();
        ui->labelCoinControlChangeLabel->clear();
    } else
        // use this to re-validate an already entered address
        coinControlChangeEdited(ui->lineEditCoinControlChange->text());

    ui->lineEditCoinControlChange->setEnabled((state == Qt::Checked));
}

// Coin Control: custom change address changed
void ReissueAssetDialog::coinControlChangeEdited(const QString& text)
{
    if (model && model->getAddressTableModel()) {
        // Default to no change address until verified
        (*m_coin_control).destChange = CNoDestination();
        ui->labelCoinControlChangeLabel->setStyleSheet("QLabel{color:red;}");

        const CTxDestination dest = DecodeDestination(text.toStdString());

        if (text.isEmpty()) // Nothing entered
        {
            ui->labelCoinControlChangeLabel->setText("");
        } else if (!IsValidDestination(dest)) // Invalid address
        {
            ui->labelCoinControlChangeLabel->setText(tr("Warning: Invalid Avian address"));
        } else if (!std::holds_alternative<PKHash>(dest)) {
            // The change address is given an asset output, which only a key hash address can hold
            ui->labelCoinControlChangeLabel->setText(tr("Warning: Change address must use legacy (P2PKH) format"));
        } else // Valid address
        {
            if (!model->wallet().isSpendable(dest)) {
                ui->labelCoinControlChangeLabel->setText(tr("Warning: Unknown change address"));

                // confirmation dialog
                QMessageBox::StandardButton btnRetVal = QMessageBox::question(this, tr("Confirm custom change address"), tr("The address you selected for change is not part of this wallet. Any or all funds in your wallet may be sent to this address. Are you sure?"),
                    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);

                if (btnRetVal == QMessageBox::Yes)
                    (*m_coin_control).destChange = dest;
                else {
                    ui->lineEditCoinControlChange->setText("");
                    ui->labelCoinControlChangeLabel->setStyleSheet("QLabel{color:black;}");
                    ui->labelCoinControlChangeLabel->setText("");
                }
            } else // Known change address
            {
                ui->labelCoinControlChangeLabel->setStyleSheet("QLabel{color:black;}");

                // Query label
                QString associatedLabel = model->getAddressTableModel()->labelForAddress(text);
                if (!associatedLabel.isEmpty())
                    ui->labelCoinControlChangeLabel->setText(associatedLabel);
                else
                    ui->labelCoinControlChangeLabel->setText(tr("(no label)"));

                (*m_coin_control).destChange = dest;
            }
        }
    }
}

// Coin Control: update labels
void ReissueAssetDialog::coinControlUpdateLabels()
{
    if (!model || !model->getOptionsModel())
        return;

    updateCoinControlState((*m_coin_control));

    // set pay amounts
    CoinControlDialog::payAmounts.clear();
    CoinControlDialog::fSubtractFeeFromAmount = false;

    CoinControlDialog::payAmounts.append(GetBurnAmount(AssetType::REISSUE));

    if ((*m_coin_control).HasSelected()) {
        // actual coin control calculation
        CoinControlDialog::updateLabels((*m_coin_control), model, this);

        // show coin control stats
        ui->labelCoinControlAutomaticallySelected->hide();
        ui->widgetCoinControl->show();
    } else {
        // hide coin control stats
        ui->labelCoinControlAutomaticallySelected->show();
        ui->widgetCoinControl->hide();
        ui->labelCoinControlInsuffFunds->hide();
    }
}

void ReissueAssetDialog::minimizeFeeSection(bool fMinimize)
{
    ui->labelFeeMinimized->setVisible(fMinimize);
    ui->buttonChooseFee->setVisible(fMinimize);
    ui->buttonMinimizeFee->setVisible(!fMinimize);
    ui->frameFeeSelection->setVisible(!fMinimize);
    ui->horizontalLayoutSmartFee->setContentsMargins(0, (fMinimize ? 0 : 6), 0, 0);
    fFeeMinimized = fMinimize;
}

void ReissueAssetDialog::on_buttonChooseFee_clicked()
{
    minimizeFeeSection(false);
}

void ReissueAssetDialog::on_buttonMinimizeFee_clicked()
{
    updateFeeMinimizedLabel();
    minimizeFeeSection(true);
}

void ReissueAssetDialog::setMinimumFee()
{
    ui->customFee->setValue(model->wallet().getRequiredFee(1000));
}

void ReissueAssetDialog::updateFeeSectionControls()
{
    ui->confTargetSelector->setEnabled(ui->radioSmartFee->isChecked());
    ui->labelSmartFee->setEnabled(ui->radioSmartFee->isChecked());
    ui->labelSmartFee2->setEnabled(ui->radioSmartFee->isChecked());
    ui->labelSmartFee3->setEnabled(ui->radioSmartFee->isChecked());
    ui->labelFeeEstimation->setEnabled(ui->radioSmartFee->isChecked());
    ui->checkBoxMinimumFee->setEnabled(ui->radioCustomFee->isChecked());
    ui->labelMinFeeWarning->setEnabled(ui->radioCustomFee->isChecked());
    ui->labelCustomPerKilobyte->setEnabled(ui->radioCustomFee->isChecked() && !ui->checkBoxMinimumFee->isChecked());
    ui->customFee->setEnabled(ui->radioCustomFee->isChecked() && !ui->checkBoxMinimumFee->isChecked());
}

void ReissueAssetDialog::updateFeeMinimizedLabel()
{
    if (!model || !model->getOptionsModel())
        return;

    if (ui->radioSmartFee->isChecked())
        ui->labelFeeMinimized->setText(ui->labelSmartFee->text());
    else {
        ui->labelFeeMinimized->setText(BitcoinUnits::formatWithUnit(model->getOptionsModel()->getDisplayUnit(), ui->customFee->value()) + "/kB");
    }
}

void ReissueAssetDialog::updateMinFeeLabel()
{
    if (model && model->getOptionsModel())
        ui->checkBoxMinimumFee->setText(tr("Pay only the required fee of %1").arg(BitcoinUnits::formatWithUnit(model->getOptionsModel()->getDisplayUnit(), model->wallet().getRequiredFee(1000)) + "/kB"));
}

void ReissueAssetDialog::onUnitChanged(int value)
{
    QString text;
    text += "e.g. 1";
    // Add the period
    if (value > 0)
        text += ".";

    // Add the remaining zeros
    for (int i = 0; i < value; i++) {
        text += "0";
    }

    ui->unitExampleLabel->setText(text);

    buildUpdatedData();
    CheckFormState();
}

void ReissueAssetDialog::updateAssetsList()
{
    updateAssetsListAsync();
}

void ReissueAssetDialog::updateAssetsListAsync()
{
    // One read at a time; a block during a sync asks for many
    if (m_list_loading) {
        m_list_reload = true;
        return;
    }
    m_list_loading = true;

    // Run asset loading in background thread to avoid blocking UI. The thread is given
    // what it needs and reports through a guarded pointer: the page can be closed
    // while it waits for a lock. It holds a reference to the wallet, which can be closed
    // meanwhile too; one already taken out of the node's list is not read.
    std::shared_ptr<wallet::CWallet> pwallet;
    if (model && model->wallet().wallet()) {
        if (wallet::WalletContext* context{model->node().walletLoader().context()}) {
            pwallet = wallet::GetWallet(*context, model->wallet().wallet()->GetName());
        }
    }
    const QPointer<ReissueAssetDialog> self{this};
    const auto loaded = [self](const QStringList& names) {
        QMetaObject::invokeMethod(qApp, [self, names]() { if (self) self->onAssetsListLoaded(names); }, Qt::QueuedConnection);
    };
    std::thread([pwallet, loaded]() {
        try {
            QStringList list;
            list << "";

            std::vector<std::string> administered;
            if (pwallet) {
                LOCK(pwallet->cs_wallet);
                wallet::CoinFilterParams params;
                params.min_amount = 0;
                wallet::CoinsResult available = wallet::AvailableCoinsWithAssets(*pwallet, nullptr, std::nullopt, params);
                for (const auto& [assetName, assetOutputs] : available.mapAssetCoins) {
                    // Only show assets for which we have the owner token (admin rights)
                    if (IsAssetNameAnOwner(assetName)) {
                        std::string baseName = assetName;
                        baseName.pop_back(); // Remove '!' suffix
                        administered.push_back(baseName);
                    }
                }
            }
            // The owner token of NAME also administers the restricted asset $NAME. Only
            // a root asset can have one, so only those names are looked up.
            for (const std::string& name : administered) {
                list << QString::fromStdString(name);
                if (!IsAssetNameARoot(name)) continue;
                const std::string restricted{RESTRICTED_CHAR + name};
                LOCK(cs_main);
                if (passets && passets->CheckIfAssetExists(restricted)) list << QString::fromStdString(restricted);
            }

            // Update UI on main thread
            loaded(list);
        } catch (const std::exception& e) {
            qWarning() << "Error loading assets list:" << e.what();
            QStringList emptyList;
            emptyList << "";
            loaded(emptyList);
        }
    }).detach();
}

void ReissueAssetDialog::onAssetsListLoaded(QStringList assetsList)
{
    m_list_loading = false;

    // An unchanged list is left alone, as setting it again would wipe what is typed in the box.
    // A changed one keeps the asset picked, unless its owner token has left the wallet.
    if (assetsList != stringModel->stringList()) {
        const QString picked{QString::fromStdString(asset->strName)};
        stringModel->setStringList(assetsList);
        if (!picked.isEmpty()) {
            const int idx{ui->comboBox->findText(picked)};
            if (idx > 0) {
                ui->comboBox->setCurrentIndex(idx);
            } else {
                clear();
            }
        }
    }

    // If a pre-selection was requested (e.g. from the asset list context menu), apply it now
    if (!m_pendingAssetName.isEmpty()) {
        int idx = ui->comboBox->findText(m_pendingAssetName);
        if (idx >= 0) {
            ui->comboBox->setCurrentIndex(idx);
            onAssetSelected(idx);
            m_pendingAssetName.clear();
        } else if (!m_list_reload) {
            // A list read before the request may lack the asset; the queued read is newer
            m_pendingAssetName.clear();
        }
    }

    if (m_list_reload) {
        m_list_reload = false;
        updateAssetsListAsync();
    }
}

void ReissueAssetDialog::clear()
{
    ui->comboBox->setCurrentIndex(0);
    ui->addressText->clear();
    ui->quantitySpinBox->setValue(0);
    ui->unitSpinBox->setMinimum(0);
    ui->unitSpinBox->setValue(0);
    onUnitChanged(0);
    ui->reissuableBox->setChecked(true);
    ui->ipfsBox->setChecked(false);
    ui->ipfsText->setDisabled(true);
    ui->ipfsText->clear();
    ui->lineEditVerifierString->clear();
    hideMessage();

    disableAll();
    asset->SetNull();
    setDisplayedDataToNone();

    updateAssetsList();
}

void ReissueAssetDialog::onClearButtonClicked()
{
    clear();
}

void ReissueAssetDialog::focusReissueAsset(const QModelIndex& index)
{
    QString name = index.data(AssetTableModel::AssetNameRole).toString();
    if (IsAssetNameAnOwner(name.toStdString()))
        name = name.left(name.size() - 1);

    // Store the name; onAssetsListLoaded will select it once the async list population finishes
    m_pendingAssetName = name;
    clear(); // triggers updateAssetsListAsync()

    ui->quantitySpinBox->setFocus();
}

void ReissueAssetDialog::restrictedAssetSelected()
{
    ui->addressLabel->show();
    ui->addressText->show();

    ui->labelVerifierString->show();
    ui->lineEditVerifierString->show();
}

void ReissueAssetDialog::restrictedAssetUnselected()
{
    ui->labelVerifierString->hide();
    ui->lineEditVerifierString->hide();
    ui->labelReissueVerifierStringErrorMessage->hide();

    bool fCoinControlEnabled = this->model->getOptionsModel()->getCoinControlFeatures();
    ui->addressText->setVisible(fCoinControlEnabled);
    ui->addressLabel->setVisible(fCoinControlEnabled);
}

void ReissueAssetDialog::showInvalidVerifierStringMessage(QString string)
{
    ui->lineEditVerifierString->setStyleSheet(STYLE_INVALID);
    ui->labelReissueVerifierStringErrorMessage->setStyleSheet("color: red; font-size: 15pt;font-weight: bold;");
    ui->labelReissueVerifierStringErrorMessage->setText(string);
    ui->labelReissueVerifierStringErrorMessage->show();
}

void ReissueAssetDialog::hideInvalidVerifierStringMessage()
{
    ui->lineEditVerifierString->setStyleSheet(STYLE_VALID);
    ui->labelReissueVerifierStringErrorMessage->clear();
    ui->labelReissueVerifierStringErrorMessage->hide();
}
