// Copyright (c) 2015-2022 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/test/wallettests.h>
#include <qt/test/util.h>

#include <wallet/coincontrol.h>
#include <assets/assets.h>
#include <assets/assettypes.h>
#include <interfaces/chain.h>
#include <interfaces/node.h>
#include <kernel/chain.h>
#include <key_io.h>
#include <qt/assettablemodel.h>
#include <qt/bitcoinamountfield.h>
#include <qt/bitcoinunits.h>
#include <qt/clientmodel.h>
#include <qt/createassetdialog.h>
#include <qt/duster.h>
#include <qt/myrestrictedassetrecord.h>
#include <qt/myrestrictedassettablemodel.h>
#include <qt/optionsmodel.h>
#include <qt/overviewpage.h>
#include <qt/platformstyle.h>
#include <qt/qvalidatedlineedit.h>
#include <qt/receivecoinsdialog.h>
#include <qt/receiverequestdialog.h>
#include <qt/recentrequeststablemodel.h>
#include <qt/reissueassetdialog.h>
#include <qt/restrictedassetsdialog.h>
#include <qt/restrictedfreezeaddress.h>
#include <qt/sendcoinsdialog.h>
#include <qt/sendcoinsentry.h>
#include <qt/transactionfilterproxy.h>
#include <qt/transactionrecord.h>
#include <qt/transactiontablemodel.h>
#include <qt/transactionview.h>
#include <qt/walletmodel.h>
#include <script/solver.h>
#include <test/util/setup_common.h>
#include <psbt.h>
#include <util/strencodings.h>
#include <validation.h>
#include <wallet/asset_tx.h>
#include <wallet/spend.h>
#include <wallet/test/util.h>
#include <wallet/wallet.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QObject>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QTextEdit>
#include <QListView>
#include <QDialogButtonBox>

using wallet::AddWallet;
using wallet::CWallet;
using wallet::CreateMockableWalletDatabase;
using wallet::RemoveWallet;
using wallet::WALLET_FLAG_DESCRIPTORS;
using wallet::WALLET_FLAG_DISABLE_PRIVATE_KEYS;
using wallet::WalletContext;
using wallet::WalletDescriptor;
using wallet::WalletRescanReserver;

namespace
{
//! Press "Yes" or "Cancel" buttons in modal send confirmation dialog.
void ConfirmSend(QString* text = nullptr, QMessageBox::StandardButton confirm_type = QMessageBox::Yes)
{
    QTimer::singleShot(0, [text, confirm_type]() {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->inherits("SendConfirmationDialog")) {
                SendConfirmationDialog* dialog = qobject_cast<SendConfirmationDialog*>(widget);
                if (text) *text = dialog->text();
                QAbstractButton* button = dialog->button(confirm_type);
                button->setEnabled(true);
                button->click();
            }
        }
    });
}

//! Send coins to address and return txid.
Txid SendCoins(CWallet& wallet, SendCoinsDialog& sendCoinsDialog, const CTxDestination& address, CAmount amount, bool rbf,
                  QMessageBox::StandardButton confirm_type = QMessageBox::Yes)
{
    QVBoxLayout* entries = sendCoinsDialog.findChild<QVBoxLayout*>("entries");
    SendCoinsEntry* entry = qobject_cast<SendCoinsEntry*>(entries->itemAt(0)->widget());
    entry->findChild<QValidatedLineEdit*>("payTo")->setText(QString::fromStdString(EncodeDestination(address)));
    entry->findChild<BitcoinAmountField*>("payAmount")->setValue(amount);
    sendCoinsDialog.findChild<QFrame*>("frameFee")
        ->findChild<QFrame*>("frameFeeSelection")
        ->findChild<QCheckBox*>("optInRBF")
        ->setCheckState(rbf ? Qt::Checked : Qt::Unchecked);
    Txid txid;
    boost::signals2::scoped_connection c(wallet.NotifyTransactionChanged.connect([&txid](const Txid& hash, ChangeType status) {
        if (status == CT_NEW) txid = hash;
    }));
    ConfirmSend(/*text=*/nullptr, confirm_type);
    bool invoked = QMetaObject::invokeMethod(&sendCoinsDialog, "sendButtonClicked", Q_ARG(bool, false));
    assert(invoked);
    return txid;
}

//! Find index of txid in transaction list.
QModelIndex FindTx(const QAbstractItemModel& model, const Txid& txid)
{
    QString hash = QString::fromStdString(txid.ToString());
    int rows = model.rowCount({});
    for (int row = 0; row < rows; ++row) {
        QModelIndex index = model.index(row, 0, {});
        if (model.data(index, TransactionTableModel::TxHashRole) == hash) {
            return index;
        }
    }
    return {};
}

//! Invoke bumpfee on txid and check results.
void BumpFee(TransactionView& view, const Txid& txid, bool expectDisabled, std::string expectError, bool cancel)
{
    QTableView* table = view.findChild<QTableView*>("transactionView");
    QModelIndex index = FindTx(*table->selectionModel()->model(), txid);
    QVERIFY2(index.isValid(), "Could not find BumpFee txid");

    // Select row in table, invoke context menu, and make sure bumpfee action is
    // enabled or disabled as expected.
    QAction* action = view.findChild<QAction*>("bumpFeeAction");
    table->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    action->setEnabled(expectDisabled);
    table->customContextMenuRequested({});
    QCOMPARE(action->isEnabled(), !expectDisabled);

    action->setEnabled(true);
    QString text;
    if (expectError.empty()) {
        ConfirmSend(&text, cancel ? QMessageBox::Cancel : QMessageBox::Yes);
    } else {
        ConfirmMessage(&text, 0ms);
    }
    action->trigger();
    QVERIFY(text.indexOf(QString::fromStdString(expectError)) != -1);
}

void CompareBalance(WalletModel& walletModel, CAmount expected_balance, QLabel* balance_label_to_check)
{
    BitcoinUnit unit = walletModel.getOptionsModel()->getDisplayUnit();
    QString balanceComparison = BitcoinUnits::formatWithUnit(unit, expected_balance, false, BitcoinUnits::SeparatorStyle::ALWAYS);
    QCOMPARE(balance_label_to_check->text().trimmed(), balanceComparison);
}

// Verify the 'useAvailableBalance' functionality. With and without manually selected coins.
// Case 1: No coin control selected coins.
// 'useAvailableBalance' should fill the amount edit box with the total available balance
// Case 2: With coin control selected coins.
// 'useAvailableBalance' should fill the amount edit box with the sum of the selected coins values.
void VerifyUseAvailableBalance(SendCoinsDialog& sendCoinsDialog, const WalletModel& walletModel)
{
    // Verify first entry amount and "useAvailableBalance" button
    QVBoxLayout* entries = sendCoinsDialog.findChild<QVBoxLayout*>("entries");
    QVERIFY(entries->count() == 1); // only one entry
    SendCoinsEntry* send_entry = qobject_cast<SendCoinsEntry*>(entries->itemAt(0)->widget());
    QVERIFY(send_entry->getValue().amount == 0);
    // Now click "useAvailableBalance", check updated balance (the entire wallet balance should be set)
    Q_EMIT send_entry->useAvailableBalance(send_entry);
    QVERIFY(send_entry->getValue().amount == walletModel.getCachedBalance().balance);

    // Now manually select two coins and click on "useAvailableBalance". Then check updated balance
    // (only the sum of the selected coins should be set).
    int COINS_TO_SELECT = 2;
    auto coins = walletModel.wallet().listCoins();
    CAmount sum_selected_coins = 0;
    int selected = 0;
    QVERIFY(coins.size() == 1); // context check, coins received only on one destination
    for (const auto& [outpoint, tx_out] : coins.begin()->second) {
        sendCoinsDialog.getCoinControl()->Select(outpoint);
        sum_selected_coins += tx_out.txout.nValue;
        if (++selected == COINS_TO_SELECT) break;
    }
    QVERIFY(selected == COINS_TO_SELECT);

    // Now that we have 2 coins selected, "useAvailableBalance" should update the balance label only with
    // the sum of them.
    Q_EMIT send_entry->useAvailableBalance(send_entry);
    QVERIFY(send_entry->getValue().amount == sum_selected_coins);
}

void SyncUpWallet(const std::shared_ptr<CWallet>& wallet, interfaces::Node& node)
{
    WalletRescanReserver reserver(*wallet);
    reserver.reserve();
    CWallet::ScanResult result = wallet->ScanForWalletTransactions(Params().GetConsensus().hashGenesisBlock, /*start_height=*/0, /*max_height=*/{}, reserver, /*fUpdate=*/true, /*save_progress=*/false);
    QCOMPARE(result.status, CWallet::ScanResult::SUCCESS);
    QCOMPARE(result.last_scanned_block, WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip()->GetBlockHash()));
    QVERIFY(result.last_failed_block.IsNull());
}

std::shared_ptr<CWallet> SetupDescriptorsWallet(interfaces::Node& node, TestChain100Setup& test, bool watch_only = false)
{
    std::shared_ptr<CWallet> wallet = std::make_shared<CWallet>(node.context()->chain.get(), "", CreateMockableWalletDatabase());
    wallet->LoadWallet();
    LOCK(wallet->cs_wallet);
    wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS);
    if (watch_only) {
        wallet->SetWalletFlag(WALLET_FLAG_DISABLE_PRIVATE_KEYS);
    } else {
        wallet->SetupDescriptorScriptPubKeyMans();
    }

    // Add the coinbase key
    FlatSigningProvider provider;
    std::string error;
    std::string key_str;
    if (watch_only) {
        key_str = HexStr(test.coinbaseKey.GetPubKey());
    } else {
        key_str = EncodeSecret(test.coinbaseKey);
    }
    auto descs = Parse("combo(" + key_str + ")", provider, error, /* require_checksum=*/ false);
    assert(!descs.empty());
    assert(descs.size() == 1);
    auto& desc = descs.at(0);
    WalletDescriptor w_desc(std::move(desc), 0, 0, 1, 1);
    Assert(wallet->AddWalletDescriptor(w_desc, provider, "", false));
    const PKHash dest{test.coinbaseKey.GetPubKey()};
    wallet->SetAddressBook(dest, "", wallet::AddressPurpose::RECEIVE);
    wallet->SetLastBlockProcessed(105, WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip()->GetBlockHash()));
    SyncUpWallet(wallet, node);
    wallet->SetBroadcastTransactions(true);
    return wallet;
}

struct MiniGUI {
public:
    SendCoinsDialog sendCoinsDialog;
    TransactionView transactionView;
    OptionsModel optionsModel;
    std::unique_ptr<ClientModel> clientModel;
    std::unique_ptr<WalletModel> walletModel;

    MiniGUI(interfaces::Node& node, const PlatformStyle* platformStyle) : sendCoinsDialog(platformStyle), transactionView(platformStyle), optionsModel(node) {
        bilingual_str error;
        QVERIFY(optionsModel.Init(error));
        clientModel = std::make_unique<ClientModel>(node, &optionsModel);
    }

    void initModelForWallet(interfaces::Node& node, const std::shared_ptr<CWallet>& wallet, const PlatformStyle* platformStyle)
    {
        WalletContext& context = *node.walletLoader().context();
        AddWallet(context, wallet);
        walletModel = std::make_unique<WalletModel>(interfaces::MakeWallet(context, wallet), *clientModel, platformStyle);
        RemoveWallet(context, wallet, /* load_on_start= */ std::nullopt);
        sendCoinsDialog.setModel(walletModel.get());
        transactionView.setModel(walletModel.get());
    }

};

//! Simple qt wallet tests.
//
// Test widgets can be debugged interactively calling show() on them and
// manually running the event loop, e.g.:
//
//     sendCoinsDialog.show();
//     QEventLoop().exec();
//
// This also requires overriding the default minimal Qt platform:
//
//     QT_QPA_PLATFORM=xcb     build/bin/test_bitcoin-qt  # Linux
//     QT_QPA_PLATFORM=windows build/bin/test_bitcoin-qt  # Windows
//     QT_QPA_PLATFORM=cocoa   build/bin/test_bitcoin-qt  # macOS
void TestGUI(interfaces::Node& node, const std::shared_ptr<CWallet>& wallet)
{
    // Create widgets for sending coins and listing transactions.
    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, wallet, platformStyle.get());
    WalletModel& walletModel = *mini_gui.walletModel;
    SendCoinsDialog& sendCoinsDialog = mini_gui.sendCoinsDialog;
    TransactionView& transactionView = mini_gui.transactionView;

    // Update walletModel cached balance which will trigger an update for the 'labelBalance' QLabel.
    walletModel.pollBalanceChanged();
    // Check balance in send dialog
    CompareBalance(walletModel, walletModel.wallet().getBalance(), sendCoinsDialog.findChild<QLabel*>("labelBalance"));

    // Check 'UseAvailableBalance' functionality
    VerifyUseAvailableBalance(sendCoinsDialog, walletModel);

    // Send two transactions, and verify they are added to transaction list.
    TransactionTableModel* transactionTableModel = walletModel.getTransactionTableModel();
    QCOMPARE(transactionTableModel->rowCount({}), 105);
    Txid txid1 = SendCoins(*wallet.get(), sendCoinsDialog, PKHash(), 5 * COIN, /*rbf=*/false);
    Txid txid2 = SendCoins(*wallet.get(), sendCoinsDialog, PKHash(), 10 * COIN, /*rbf=*/true);
    // Transaction table model updates on a QueuedConnection, so process events to ensure it's updated.
    qApp->processEvents();
    QCOMPARE(transactionTableModel->rowCount({}), 107);
    QVERIFY(FindTx(*transactionTableModel, txid1).isValid());
    QVERIFY(FindTx(*transactionTableModel, txid2).isValid());

    // Call bumpfee. Test canceled fullrbf bump, canceled bip-125-rbf bump, passing bump, and then failing bump.
    BumpFee(transactionView, txid1, /*expectDisabled=*/false, /*expectError=*/{}, /*cancel=*/true);
    BumpFee(transactionView, txid2, /*expectDisabled=*/false, /*expectError=*/{}, /*cancel=*/true);
    BumpFee(transactionView, txid2, /*expectDisabled=*/false, /*expectError=*/{}, /*cancel=*/false);
    BumpFee(transactionView, txid2, /*expectDisabled=*/true, /*expectError=*/"already bumped", /*cancel=*/false);

    // Check current balance on OverviewPage
    OverviewPage overviewPage(platformStyle.get());
    overviewPage.setWalletModel(&walletModel);
    walletModel.pollBalanceChanged(); // Manual balance polling update
    CompareBalance(walletModel, walletModel.wallet().getBalance(), overviewPage.findChild<QLabel*>("labelBalance"));

    // Check Request Payment button
    ReceiveCoinsDialog receiveCoinsDialog(platformStyle.get());
    receiveCoinsDialog.setModel(&walletModel);
    RecentRequestsTableModel* requestTableModel = walletModel.getRecentRequestsTableModel();

    // Label input
    QLineEdit* labelInput = receiveCoinsDialog.findChild<QLineEdit*>("reqLabel");
    labelInput->setText("TEST_LABEL_1");

    // Amount input
    BitcoinAmountField* amountInput = receiveCoinsDialog.findChild<BitcoinAmountField*>("reqAmount");
    amountInput->setValue(1);

    // Message input
    QLineEdit* messageInput = receiveCoinsDialog.findChild<QLineEdit*>("reqMessage");
    messageInput->setText("TEST_MESSAGE_1");
    int initialRowCount = requestTableModel->rowCount({});
    QPushButton* requestPaymentButton = receiveCoinsDialog.findChild<QPushButton*>("receiveButton");
    requestPaymentButton->click();
    QString address;
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (widget->inherits("ReceiveRequestDialog")) {
            ReceiveRequestDialog* receiveRequestDialog = qobject_cast<ReceiveRequestDialog*>(widget);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("payment_header")->text(), QString("Payment information"));
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("uri_tag")->text(), QString("URI:"));
            QString uri = receiveRequestDialog->QObject::findChild<QLabel*>("uri_content")->text();
            QCOMPARE(uri.count("bitcoin:"), 2);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("address_tag")->text(), QString("Address:"));
            QVERIFY(address.isEmpty());
            address = receiveRequestDialog->QObject::findChild<QLabel*>("address_content")->text();
            QVERIFY(!address.isEmpty());

            QCOMPARE(uri.count("amount=0.00000001"), 2);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("amount_tag")->text(), QString("Amount:"));
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("amount_content")->text(), QString::fromStdString("0.00000001 " + CURRENCY_UNIT));

            QCOMPARE(uri.count("label=TEST_LABEL_1"), 2);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("label_tag")->text(), QString("Label:"));
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("label_content")->text(), QString("TEST_LABEL_1"));

            QCOMPARE(uri.count("message=TEST_MESSAGE_1"), 2);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("message_tag")->text(), QString("Message:"));
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("message_content")->text(), QString("TEST_MESSAGE_1"));
        }
    }

    // Clear button
    QPushButton* clearButton = receiveCoinsDialog.findChild<QPushButton*>("clearButton");
    clearButton->click();
    QCOMPARE(labelInput->text(), QString(""));
    QCOMPARE(amountInput->value(), CAmount(0));
    QCOMPARE(messageInput->text(), QString(""));

    // Check addition to history
    int currentRowCount = requestTableModel->rowCount({});
    QCOMPARE(currentRowCount, initialRowCount+1);

    // Check addition to wallet
    std::vector<std::string> requests = walletModel.wallet().getAddressReceiveRequests();
    QCOMPARE(requests.size(), size_t{1});
    RecentRequestEntry entry;
    DataStream{MakeUCharSpan(requests[0])} >> entry;
    QCOMPARE(entry.nVersion, int{1});
    QCOMPARE(entry.id, int64_t{1});
    QVERIFY(entry.date.isValid());
    QCOMPARE(entry.recipient.address, address);
    QCOMPARE(entry.recipient.label, QString{"TEST_LABEL_1"});
    QCOMPARE(entry.recipient.amount, CAmount{1});
    QCOMPARE(entry.recipient.message, QString{"TEST_MESSAGE_1"});
    QCOMPARE(entry.recipient.sPaymentRequest, std::string{});
    QCOMPARE(entry.recipient.authenticatedMerchant, QString{});

    // Check Remove button
    QTableView* table = receiveCoinsDialog.findChild<QTableView*>("recentRequestsView");
    table->selectRow(currentRowCount-1);
    QPushButton* removeRequestButton = receiveCoinsDialog.findChild<QPushButton*>("removeRequestButton");
    removeRequestButton->click();
    QCOMPARE(requestTableModel->rowCount({}), currentRowCount-1);

    // Check removal from wallet
    QCOMPARE(walletModel.wallet().getAddressReceiveRequests().size(), size_t{0});
}

void TestGUIWatchOnly(interfaces::Node& node, TestChain100Setup& test)
{
    const std::shared_ptr<CWallet>& wallet = SetupDescriptorsWallet(node, test, /*watch_only=*/true);

    // Create widgets and init models
    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, wallet, platformStyle.get());
    WalletModel& walletModel = *mini_gui.walletModel;
    SendCoinsDialog& sendCoinsDialog = mini_gui.sendCoinsDialog;

    // Update walletModel cached balance which will trigger an update for the 'labelBalance' QLabel.
    walletModel.pollBalanceChanged();
    // Check balance in send dialog
    CompareBalance(walletModel, walletModel.wallet().getBalances().balance,
                   sendCoinsDialog.findChild<QLabel*>("labelBalance"));

    // Set change address
    sendCoinsDialog.getCoinControl()->destChange = PKHash{test.coinbaseKey.GetPubKey()};

    // Time to reject "save" PSBT dialog ('SendCoins' locks the main thread until the dialog receives the event).
    QTimer timer;
    timer.setInterval(500);
    QObject::connect(&timer, &QTimer::timeout, [&](){
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->inherits("QMessageBox") && widget->objectName().compare("psbt_copied_message") == 0) {
                QMessageBox* dialog = qobject_cast<QMessageBox*>(widget);
                QAbstractButton* button = dialog->button(QMessageBox::Discard);
                button->setEnabled(true);
                button->click();
                timer.stop();
                break;
            }
        }
    });
    timer.start(500);

    // Send tx and verify PSBT copied to the clipboard.
    SendCoins(*wallet.get(), sendCoinsDialog, PKHash(), 5 * COIN, /*rbf=*/false, QMessageBox::Save);
    const std::string& psbt_string = QApplication::clipboard()->text().toStdString();
    QVERIFY(!psbt_string.empty());

    // Decode psbt
    std::optional<std::vector<unsigned char>> decoded_psbt = DecodeBase64(psbt_string);
    QVERIFY(decoded_psbt);
    PartiallySignedTransaction psbt;
    std::string err;
    QVERIFY(DecodeRawPSBT(psbt, MakeByteSpan(*decoded_psbt), err));
}

void TestGUI(interfaces::Node& node)
{
    // Set up wallet and chain with 105 blocks (5 mature blocks for spending).
    TestChain100Setup test;
    for (int i = 0; i < 5; ++i) {
        test.CreateAndProcessBlock({}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()));
    }
    auto wallet_loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = wallet_loader.get();
    node.setContext(&test.m_node);

    // "Full" GUI tests, use descriptor wallet
    const std::shared_ptr<CWallet>& desc_wallet = SetupDescriptorsWallet(node, test);
    TestGUI(node, desc_wallet);

    // Legacy watch-only wallet test
    // Verify PSBT creation.
    TestGUIWatchOnly(node, test);
}

//! Issue an asset from the wallet, to the coinbase key, and confirm it.
void IssueAsset(interfaces::Node& node, TestChain100Setup& test, const std::shared_ptr<CWallet>& wallet, const CNewAsset& asset, std::string* verifier = nullptr)
{
    wallet::CCoinControl coin_control;
    std::pair<int, std::string> error;
    CTransactionRef tx;
    CAmount fee{0};
    std::string txid;
    const std::string address{EncodeDestination(PKHash{test.coinbaseKey.GetPubKey()})};
    QVERIFY2(wallet::CreateAssetTransaction(*wallet, coin_control, asset, address, error, tx, fee, verifier), error.second.c_str());
    QVERIFY2(wallet::SendAssetTransaction(*wallet, tx, error, txid), error.second.c_str());
    test.CreateAndProcessBlock({CMutableTransaction{*tx}}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()));
    // The scan runs up to the block the wallet takes for the tip
    const CBlockIndex* tip{WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip())};
    WITH_LOCK(wallet->cs_wallet, wallet->SetLastBlockProcessed(tip->nHeight, tip->GetBlockHash()));
    SyncUpWallet(wallet, node);
}

QStringList Items(const QComboBox& box)
{
    QStringList items;
    for (int i = 0; i < box.count(); ++i) items << box.itemText(i);
    return items;
}

//! The Create Assets page: the assets offered as parents follow the asset type, the name
//! shown beside the field is the name that will be issued, and nothing shows that is off.
void TestCreateAssetDialog(interfaces::Node& node)
{
    TestChain100Setup test;
    for (int i = 0; i < 5; ++i) {
        test.CreateAndProcessBlock({}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()));
    }
    auto wallet_loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = wallet_loader.get();
    node.setContext(&test.m_node);
    const std::shared_ptr<CWallet>& wallet = SetupDescriptorsWallet(node, test);

    IssueAsset(node, test, wallet, CNewAsset{"PARENT", 10 * COIN});
    IssueAsset(node, test, wallet, CNewAsset{"PARENT/SUB", 10 * COIN});
    IssueAsset(node, test, wallet, CNewAsset{"#KYC", 2 * COIN, 0, 0, 0, ""});
    IssueAsset(node, test, wallet, CNewAsset{"#KYC/#EU", 1 * COIN, 0, 0, 0, ""});

    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, wallet, platformStyle.get());
    CreateAssetDialog dialog(platformStyle.get());
    dialog.setModel(mini_gui.walletModel.get());

    auto* type = dialog.findChild<QComboBox*>("assetType");
    auto* list = dialog.findChild<QComboBox*>("assetList");
    auto* name = dialog.findChild<QLineEdit*>("nameText");
    auto* full_name = dialog.findChild<QLabel*>("assetFullName");
    QVERIFY(type && list && name && full_name);
    const auto select_type = [&](AssetType asset_type) {
        type->setCurrentIndex(IntFromAssetType(asset_type));
        Q_EMIT type->activated(IntFromAssetType(asset_type));
    };
    const auto select_parent = [&](const QString& parent) {
        const int index{list->findText(parent)};
        QVERIFY(index > 0);
        list->setCurrentIndex(index);
        Q_EMIT list->activated(index);
    };

    // The name system fields are off until their box is ticked
    QVERIFY(dialog.findChild<QLineEdit*>("ansText")->isHidden());
    QVERIFY(dialog.findChild<QComboBox*>("ansType")->isHidden());

    // Assets with an owner token, for a unique asset
    const QStringList owned{"", "PARENT", "PARENT/SUB"};
    select_type(AssetType::UNIQUE);
    QCOMPARE(Items(*list), owned);
    // Qualifiers, and not sub-qualifiers, for a sub-qualifier
    select_type(AssetType::SUB_QUALIFIER);
    QCOMPARE(Items(*list), (QStringList{"", "#KYC"}));
    // and the owned assets again on the way back
    select_type(AssetType::UNIQUE);
    QCOMPARE(Items(*list), owned);
    select_type(AssetType::SUB);
    QCOMPARE(Items(*list), owned);
    // Main assets only, for a restricted asset
    select_type(AssetType::RESTRICTED);
    QCOMPARE(Items(*list), (QStringList{"", "PARENT"}));
    QCOMPARE(list->currentText(), QString{});
    select_parent("PARENT");
    QCOMPARE(name->text(), QString{"$PARENT"});

    // The parent stays selected between the types that have one
    select_type(AssetType::SUB);
    select_parent("PARENT");
    name->setText("child");
    QCOMPARE(name->text(), QString{"CHILD"});
    QCOMPARE(full_name->text(), QString{"PARENT<font color=green>/CHILD</font>"});
    select_type(AssetType::UNIQUE);
    QCOMPARE(list->currentText(), QString{"PARENT"});
    QCOMPARE(full_name->text(), QString{"PARENT<font color=green>#CHILD</font>"});

    // A qualifier has no parent, and its name starts with '#'
    select_type(AssetType::QUALIFIER);
    QCOMPARE(name->text(), QString{"#CHILD"});
    QCOMPARE(full_name->text(), QString{"<font color=green>#CHILD</font>"});
    QVERIFY(dialog.findChild<QLabel*>("messageLabel")->isHidden());
    name->clear();
    name->setText("test");
    QCOMPARE(name->text(), QString{"#TEST"});
    QCOMPARE(full_name->text(), QString{"<font color=green>#TEST</font>"});

    // A sub-qualifier is named after the qualifier picked
    select_type(AssetType::SUB_QUALIFIER);
    select_parent("#KYC");
    QCOMPARE(full_name->text(), QString{"#KYC<font color=green>/#TEST</font>"});

    // The name of a message channel keeps the case it is typed in, and has twelve characters
    select_type(AssetType::MSGCHANNEL);
    select_parent("PARENT");
    name->clear();
    name->setText("news_Feed");
    QCOMPARE(name->text(), QString{"news_Feed"});
    QCOMPARE(full_name->text(), QString{"PARENT<font color=green>~news_Feed</font>"});
    QVERIFY(dialog.findChild<QWidget*>("availabilityButton")->isEnabled());
    QCOMPARE(name->maxLength(), 12);
    // and under another type the same text is put in capitals
    select_type(AssetType::SUB);
    QCOMPARE(name->text(), QString{"NEWS_FEED"});

    // An asset the wallet receives while the page is closed is there when it opens
    IssueAsset(node, test, wallet, CNewAsset{"LATER", 10 * COIN});
    select_type(AssetType::UNIQUE);
    dialog.show();
    QVERIFY(Items(*list).contains("LATER"));
    dialog.hide();

    // The freeze tab offers the restricted assets that exist, of the main assets the wallet
    // administers, and not a name for each of those
    FreezeAddress freeze(platformStyle.get());
    freeze.setWalletModel(mini_gui.walletModel.get());
    AssetTableModel* assets{mini_gui.walletModel->getAssetTableModel()};
    auto* restricted = freeze.findChild<QComboBox*>("assetComboBox");
    QVERIFY(restricted);
    assets->checkBalanceChanged();
    QVERIFY(assets->rowCount({}) >= 3);
    freeze.show();
    QCOMPARE(Items(*restricted), QStringList{});
    freeze.hide();
    std::string verifier{"true"};
    IssueAsset(node, test, wallet, CNewAsset{"$PARENT", 5 * COIN, 0, 1, 0, ""}, &verifier);
    assets->checkBalanceChanged();
    QCOMPARE(Items(*restricted), QStringList{});
    freeze.show();
    QCOMPARE(Items(*restricted), QStringList{"$PARENT"});
    // and one issued while the tab is open
    IssueAsset(node, test, wallet, CNewAsset{"$LATER", 5 * COIN, 0, 1, 0, ""}, &verifier);
    assets->checkBalanceChanged();
    QCOMPARE(Items(*restricted), (QStringList{"$LATER", "$PARENT"}));
    // and one the asset model has not reported, as with one issued to an address outside the
    // wallet: the block that holds it is enough
    IssueAsset(node, test, wallet, CNewAsset{"QUIET", 10 * COIN});
    assets->checkBalanceChanged();
    IssueAsset(node, test, wallet, CNewAsset{"$QUIET", 5 * COIN, 0, 1, 0, ""}, &verifier);
    QCOMPARE(Items(*restricted), (QStringList{"$LATER", "$PARENT", "$QUIET"}));
    freeze.hide();

    // Manage Assets follows the assets the wallet administers while it is shown, and keeps the
    // asset picked. Its list is read from the wallets the node has loaded.
    WalletContext& context{*node.walletLoader().context()};
    AddWallet(context, wallet);
    // Taken out again on any return: a wallet left in the node's list holds up the teardown
    struct Unregister {
        WalletContext& context;
        const std::shared_ptr<CWallet>& wallet;
        ~Unregister() { RemoveWallet(context, wallet, /*load_on_start=*/std::nullopt); }
    } unregister{context, wallet};
    ReissueAssetDialog manage(platformStyle.get());
    manage.setModel(mini_gui.walletModel.get());
    auto* reissuable = manage.findChild<QComboBox*>("comboBox");
    QVERIFY(reissuable);
    manage.show();
    QTRY_VERIFY(Items(*reissuable).contains("PARENT"));
    const int picked{reissuable->findText("PARENT")};
    reissuable->setCurrentIndex(picked);
    Q_EMIT reissuable->activated(picked);
    IssueAsset(node, test, wallet, CNewAsset{"SHOWN", 10 * COIN});
    assets->checkBalanceChanged();
    QTRY_VERIFY(Items(*reissuable).contains("SHOWN"));
    QCOMPARE(reissuable->currentText(), QString{"PARENT"});
    // and a restricted asset the asset model has not reported, after its block
    IssueAsset(node, test, wallet, CNewAsset{"$SHOWN", 5 * COIN, 0, 1, 0, ""}, &verifier);
    QTRY_VERIFY(Items(*reissuable).contains("$SHOWN"));
    QCOMPARE(reissuable->currentText(), QString{"PARENT"});
    manage.hide();
}

//! The PSBT the wallet that holds the key signs, accepted by the mempool.
void SignAndAccept(TestChain100Setup& test, const CWallet& signer, PartiallySignedTransaction psbtx, CMutableTransaction* accepted = nullptr)
{
    CMutableTransaction signed_tx;
    bool complete{false};
    QVERIFY(!signer.FillPSBT(psbtx, complete, std::nullopt, /*sign=*/true, /*bip32derivs=*/true));
    QVERIFY(complete);
    QVERIFY(FinalizeAndExtractPSBT(psbtx, signed_tx));
    const auto result{WITH_LOCK(cs_main, return test.m_node.chainman->ProcessTransaction(MakeTransactionRef(signed_tx)))};
    QVERIFY2(result.m_result_type == MempoolAcceptResult::ResultType::VALID, result.m_state.ToString().c_str());
    if (accepted) *accepted = signed_tx;
}

//! A wallet without private keys builds asset transactions unsigned and makes a PSBT of them,
//! which the wallet with the key signs. The restricted tabs refuse a change that changes nothing.
void TestAssetPSBT(interfaces::Node& node)
{
    TestChain100Setup test;
    for (int i = 0; i < 5; ++i) {
        test.CreateAndProcessBlock({}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()));
    }
    auto wallet_loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = wallet_loader.get();
    node.setContext(&test.m_node);
    // The restricted tabs ask before sending from a node that is still syncing
    test.m_node.chainman->m_cached_finished_ibd = true;

    const std::shared_ptr<CWallet>& signer = SetupDescriptorsWallet(node, test);
    const std::shared_ptr<CWallet>& watch = SetupDescriptorsWallet(node, test, /*watch_only=*/true);
    IssueAsset(node, test, signer, CNewAsset{"PSBT", 10 * COIN});
    IssueAsset(node, test, signer, CNewAsset{"#KYC", 2 * COIN, 0, 0, 0, ""});
    const CBlockIndex* tip{WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip())};
    WITH_LOCK(watch->cs_wallet, watch->SetLastBlockProcessed(tip->nHeight, tip->GetBlockHash()));
    SyncUpWallet(watch, node);
    const std::string own{EncodeDestination(PKHash{test.coinbaseKey.GetPubKey()})};
    const auto unsigned_inputs = [](const CTransaction& tx) {
        return std::all_of(tx.vin.begin(), tx.vin.end(), [](const CTxIn& in) { return in.scriptSig.empty() && in.scriptWitness.IsNull(); });
    };

    // The three builders give an unsigned transaction, and it is not sent
    std::pair<int, std::string> error;
    CAmount fee{0};
    std::string txid;
    CTransactionRef transfer;
    // This wallet's only key gives no new address, so change goes to it by name
    wallet::CCoinControl transfer_control;
    transfer_control.destChange = PKHash{test.coinbaseKey.GetPubKey()};
    QVERIFY2(wallet::CreateTransferAssetTransaction(*watch, transfer_control, {{CAssetTransfer{"PSBT", 3 * COIN}, own}}, own, error, transfer, fee), error.second.c_str());
    QVERIFY(unsigned_inputs(*transfer));
    QVERIFY(!wallet::SendAssetTransaction(*watch, transfer, error, txid));
    QVERIFY(error.second.find("no private keys") != std::string::npos);
    CTransactionRef issue;
    wallet::CCoinControl issue_control;
    issue_control.destChange = PKHash{test.coinbaseKey.GetPubKey()};
    QVERIFY2(wallet::CreateAssetTransaction(*watch, issue_control, CNewAsset{"PSBTNEW", 5 * COIN}, own, error, issue, fee), error.second.c_str());
    QVERIFY(unsigned_inputs(*issue));
    CTransactionRef reissue;
    wallet::CCoinControl reissue_control;
    reissue_control.destChange = PKHash{test.coinbaseKey.GetPubKey()};
    QVERIFY2(wallet::CreateReissueAssetTransaction(*watch, reissue_control, CReissueAsset{"PSBT", 1 * COIN, -1, 1, "", ""}, own, error, reissue, fee), error.second.c_str());
    QVERIFY(unsigned_inputs(*reissue));

    // The PSBT of the transfer is signed by the wallet with the key and accepted
    PartiallySignedTransaction transfer_psbt{CMutableTransaction{*transfer}};
    bool complete{false};
    QVERIFY(!watch->FillPSBT(transfer_psbt, complete, std::nullopt, /*sign=*/false, /*bip32derivs=*/true));
    QVERIFY(!complete);
    CMutableTransaction transfer_signed;
    SignAndAccept(test, *signer, transfer_psbt, &transfer_signed);
    // Mined, so the watch-only wallet does not pick its coins again: it hears of no mempool
    test.CreateAndProcessBlock({transfer_signed}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()));
    tip = WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip());
    WITH_LOCK(watch->cs_wallet, watch->SetLastBlockProcessed(tip->nHeight, tip->GetBlockHash()));
    SyncUpWallet(watch, node);

    // The qualifier tab of the watch-only wallet
    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, watch, platformStyle.get());
    RestrictedAssetsDialog dialog(platformStyle.get());
    dialog.setModel(mini_gui.walletModel.get());
    auto* tab = dialog.findChild<QWidget*>("tab_assign_qualifier");
    QVERIFY(tab);
    auto* qualifier = tab->findChild<QComboBox*>("assetComboBox");
    auto* assign_type = tab->findChild<QComboBox*>("assignTypeComboBox");
    auto* address = tab->findChild<QLineEdit*>("lineEditAddress");
    auto* custom_change = tab->findChild<QCheckBox*>("checkBoxChangeAddress");
    auto* change = tab->findChild<QLineEdit*>("lineEditChangeAddress");
    auto* submit = tab->findChild<QPushButton*>("buttonSubmit");
    QVERIFY(qualifier && assign_type && address && custom_change && change && submit);
    mini_gui.walletModel->getAssetTableModel()->checkBalanceChanged();
    QTRY_VERIFY(Items(*qualifier).contains("#KYC"));
    qualifier->setCurrentIndex(qualifier->findText("#KYC"));
    const std::string target{EncodeDestination(PKHash{GenerateRandomKey().GetPubKey()})};
    address->setText(QString::fromStdString(target));
    // This wallet's only key gives no new address, so change goes to it by name
    custom_change->setChecked(true);
    change->setText(QString::fromStdString(own));

    // Answers the message boxes the submit raises: "Nothing to change" and the PSBT notice
    QString refused;
    QString unexpected;
    bool psbt_shown{false};
    bool confirm_expected{false};
    QTimer boxes;
    QObject::connect(&boxes, &QTimer::timeout, [&] {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            auto* box = qobject_cast<QMessageBox*>(widget);
            if (!box || !box->isVisible()) continue;
            if (box->inherits("SendConfirmationDialog")) {
                if (!confirm_expected) {
                    unexpected += "confirmation: " + box->text() + "\n";
                    box->done(QMessageBox::Cancel);
                }
                continue;
            }
            // By its text: macOS shows no window title on a message box
            if (box->text().contains("nothing to remove")) {
                refused = box->text();
                box->button(QMessageBox::Ok)->click();
            } else if (box->objectName() == "psbt_copied_message") {
                psbt_shown = true;
                box->button(QMessageBox::Discard)->click();
            } else {
                unexpected += box->windowTitle() + ": " + box->text() + "\n";
                box->done(QMessageBox::Cancel);
            }
        }
    });
    boxes.start(100);

    // Removing a qualifier the address does not have is refused before anything is built
    assign_type->setCurrentIndex(1);
    QApplication::clipboard()->clear();
    submit->click();
    QVERIFY2(unexpected.isEmpty(), unexpected.toStdString().c_str());
    QVERIFY(refused.contains("does not have qualifier #KYC"));
    QVERIFY(QApplication::clipboard()->text().isEmpty());

    // Assigning it: the confirmation offers only "Create Unsigned", and the PSBT tags the address
    assign_type->setCurrentIndex(0);
    QString question;
    QString send_text;
    bool unsigned_offered{false};
    confirm_expected = true;
    QTimer::singleShot(0, [&] {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            auto* dialog = qobject_cast<SendConfirmationDialog*>(widget);
            if (!dialog) continue;
            question = dialog->text();
            // While it counts down, a Send that will be offered shows the seconds left
            send_text = dialog->button(QMessageBox::Yes)->text();
            QAbstractButton* create_unsigned{dialog->button(QMessageBox::Save)};
            unsigned_offered = create_unsigned != nullptr;
            if (create_unsigned) {
                create_unsigned->setEnabled(true); // not waiting for the countdown
                create_unsigned->click();
            } else {
                dialog->done(QMessageBox::Cancel);
            }
        }
    });
    submit->click();
    QVERIFY2(unexpected.isEmpty(), unexpected.toStdString().c_str());
    QVERIFY(question.contains("Assign qualifier"));
    QVERIFY(unsigned_offered);
    QVERIFY2(!send_text.isEmpty() && !send_text.contains("("), send_text.toStdString().c_str());
    QVERIFY(psbt_shown);
    boxes.stop();
    const auto decoded{DecodeBase64(QApplication::clipboard()->text().toStdString())};
    QVERIFY(decoded);
    PartiallySignedTransaction tag_psbt;
    std::string psbt_error;
    QVERIFY(DecodeRawPSBT(tag_psbt, MakeByteSpan(*decoded), psbt_error));
    bool tags_target{false};
    for (const CTxOut& out : tag_psbt.tx->vout) {
        CNullAssetTxData data;
        std::string tagged;
        if (AssetNullDataFromScript(out.scriptPubKey, data, tagged)) {
            tags_target = tagged == target && data.asset_name == "#KYC" && data.flag == 1;
        }
    }
    QVERIFY(tags_target);
    // Nothing was sent, so the address stays for another try
    QCOMPARE(address->text(), QString::fromStdString(target));
    SignAndAccept(test, *signer, tag_psbt);
}

//! The Address List of the restricted page and the wallet records behind it: a qualifier that
//! another wallet assigns to one of this wallet's addresses shows from the block that holds it,
//! is kept in the wallet file and found by a rescan, and a block that is disconnected takes its
//! change with it and brings the one before back.
void TestMyRestrictedList(interfaces::Node& node)
{
    TestChain100Setup test;
    for (int i = 0; i < 5; ++i) {
        test.CreateAndProcessBlock({}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()));
    }
    auto wallet_loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = wallet_loader.get();
    node.setContext(&test.m_node);

    // The issuer holds the coins and the qualifier
    const std::shared_ptr<CWallet>& issuer = SetupDescriptorsWallet(node, test);
    IssueAsset(node, test, issuer, CNewAsset{"#KYC", 2 * COIN, 0, 0, 0, ""});
    const auto tip = [&] { return WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip()); };
    const auto sync = [&](const std::shared_ptr<CWallet>& wallet) {
        const CBlockIndex* at{tip()};
        WITH_LOCK(wallet->cs_wallet, wallet->SetLastBlockProcessed(at->nHeight, at->GetBlockHash()));
        SyncUpWallet(wallet, node);
    };

    // The holder has keys of its own and none of the coins
    std::shared_ptr<CWallet> holder = std::make_shared<CWallet>(node.context()->chain.get(), "", CreateMockableWalletDatabase());
    holder->LoadWallet();
    {
        LOCK(holder->cs_wallet);
        holder->SetWalletFlag(WALLET_FLAG_DESCRIPTORS);
        holder->SetupDescriptorScriptPubKeyMans();
    }
    const auto holder_dest{holder->GetNewDestination(OutputType::LEGACY, "")};
    QVERIFY(holder_dest);
    const std::string theirs{EncodeDestination(*holder_dest)};
    sync(holder);
    const CWallet::MyRestrictedKey key{theirs, "#KYC"};
    const auto history = [&] {
        LOCK(holder->cs_wallet);
        const auto it{holder->m_my_restricted.find(key)};
        return it == holder->m_my_restricted.end() ? std::vector<wallet::MyRestrictedRecord>{} : it->second;
    };

    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, holder, platformStyle.get());
    QAbstractItemModel* list{mini_gui.walletModel->getMyRestrictedAssetsTableModel()};
    QCOMPARE(list->rowCount({}), 0);
    const auto row_type = [&] { return list->data(list->index(0, 0), MyRestrictedAssetsTableModel::TypeRole).toInt(); };
    const auto row_time = [&] { return list->data(list->index(0, 0), MyRestrictedAssetsTableModel::DateRole).toDateTime().toSecsSinceEpoch(); };

    // The issuer assigns the qualifier to the holder's address, or removes it, in a new block
    const std::string own{EncodeDestination(PKHash{test.coinbaseKey.GetPubKey()})};
    CTransactionRef changed;
    const auto change = [&](int8_t flag, CBlock& block) {
        wallet::CCoinControl control;
        std::vector<std::pair<CNullAssetTxData, std::string>> tag{{CNullAssetTxData{"#KYC", flag}, theirs}};
        std::pair<int, std::string> error;
        CAmount fee{0};
        std::string txid;
        QVERIFY2(wallet::CreateTransferAssetTransaction(*issuer, control, {{CAssetTransfer{"#KYC", COIN}, own}}, own, error, changed, fee, &tag), error.second.c_str());
        QVERIFY2(wallet::SendAssetTransaction(*issuer, changed, error, txid), error.second.c_str());
        block = test.CreateAndProcessBlock({CMutableTransaction{*changed}}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()));
        QCOMPARE(tip()->GetBlockHash(), block.GetHash());
        sync(issuer);
        sync(holder);
    };

    CBlock tagged_block;
    change(1, tagged_block);
    QVERIFY(changed && !QTest::currentTestFailed()); // the checks in change() only leave change()
    const CBlockIndex* tagged_index{tip()};
    const Txid tagged_txid{changed->GetHash()};
    // The transaction is none of the holder's, and the change is recorded all the same
    QVERIFY(WITH_LOCK(holder->cs_wallet, return holder->mapWallet.empty()));
    QCOMPARE(history().size(), size_t{1});
    QVERIFY(history().back().flag);
    QCOMPARE(history().back().txid, tagged_txid);
    QCOMPARE(history().back().block_time, tagged_block.GetBlockTime());
    // and the row arrives through the wallet's notification
    QTRY_COMPARE(list->rowCount({}), 1);
    QCOMPARE(list->data(list->index(0, 0), MyRestrictedAssetsTableModel::AddressRole).toString(), QString::fromStdString(theirs));
    QCOMPARE(list->data(list->index(0, 0), MyRestrictedAssetsTableModel::AssetNameRole).toString(), QString{"#KYC"});
    QCOMPARE(row_type(), int{MyRestrictedAssetRecord::Tagged});
    QCOMPARE(row_time(), qint64{tagged_block.GetBlockTime()});

    CBlock removed_block;
    change(0, removed_block);
    QVERIFY(!QTest::currentTestFailed());
    const CBlockIndex* removed_index{tip()};
    QCOMPARE(history().size(), size_t{2});
    QVERIFY(!history().back().flag);
    QTRY_COMPARE(row_type(), int{MyRestrictedAssetRecord::UnTagged});
    QCOMPARE(list->rowCount({}), 1);
    QCOMPARE(row_time(), qint64{removed_block.GetBlockTime()});

    // Both changes are kept in the wallet file
    {
        CWallet reloaded{node.context()->chain.get(), "", wallet::DuplicateMockDatabase(holder->GetDatabase())};
        QCOMPARE(reloaded.LoadWallet(), wallet::DBErrors::LOAD_OK);
        LOCK(reloaded.cs_wallet);
        const auto it{reloaded.m_my_restricted.find(key)};
        QVERIFY(it != reloaded.m_my_restricted.end());
        QCOMPARE(it->second.size(), size_t{2});
        QVERIFY(it->second.front().flag && !it->second.back().flag);
        QCOMPARE(it->second.back().block_hash, removed_block.GetHash());
    }

    // A rescan adds nothing twice, and from nothing finds both again, in chain order
    SyncUpWallet(holder, node);
    QCOMPARE(history().size(), size_t{2});
    WITH_LOCK(holder->cs_wallet, holder->m_my_restricted.clear());
    SyncUpWallet(holder, node);
    QCOMPARE(history().size(), size_t{2});
    QCOMPARE(history().front().txid, tagged_txid);
    QVERIFY(!history().back().flag);

    // A change from a block that left the chain while the wallet was away is dropped at load,
    // although it claims the greatest height: one from a block the node knows and has left
    // behind, and one from a block it does not know
    const CBlock side_block{test.CreateAndProcessBlock({}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()))};
    QCOMPARE(tip()->GetBlockHash(), side_block.GetHash());
    {
        BlockValidationState state;
        CBlockIndex* side_index{WITH_LOCK(cs_main, return node.context()->chainman->m_blockman.LookupBlockIndex(side_block.GetHash()))};
        QVERIFY(side_index && node.context()->chainman->ActiveChainstate().InvalidateBlock(state, side_index));
    }
    QCOMPARE(tip(), removed_index);
    for (const uint256& gone : {side_block.GetHash(), uint256::ONE}) {
        LOCK(holder->cs_wallet);
        wallet::MyRestrictedRecord stale{history().back()};
        stale.flag = true;
        stale.height += 10;
        stale.block_hash = gone;
        stale.txid = Txid::FromUint256(gone);
        holder->m_my_restricted[key].push_back(stale);
        holder->DropInactiveMyRestricted();
        QCOMPARE(holder->m_my_restricted[key].size(), size_t{2});
        QVERIFY(!holder->m_my_restricted[key].back().flag);
    }

    // The block of the removal is disconnected: the assignment before it is the state again
    holder->blockDisconnected(kernel::MakeBlockInfo(removed_index, &removed_block));
    QCOMPARE(history().size(), size_t{1});
    QVERIFY(history().back().flag);
    QTRY_COMPARE(row_type(), int{MyRestrictedAssetRecord::Tagged});
    QCOMPARE(row_time(), qint64{tagged_block.GetBlockTime()});
    // and with the block of the assignment the row goes
    holder->blockDisconnected(kernel::MakeBlockInfo(tagged_index, &tagged_block));
    QVERIFY(history().empty());
    QVERIFY(WITH_LOCK(holder->cs_wallet, return holder->m_my_restricted.empty()));
    QTRY_COMPARE(list->rowCount({}), 0);
}

//! Presses the default button of each message box that comes up and keeps what it said.
struct MessageBoxAnswerer {
    QTimer timer;
    QStringList texts;
    MessageBoxAnswerer()
    {
        QObject::connect(&timer, &QTimer::timeout, [this] {
            for (QWidget* widget : QApplication::topLevelWidgets()) {
                auto* box = qobject_cast<QMessageBox*>(widget);
                if (!box || !box->isVisible()) continue;
                texts << box->text();
                QAbstractButton* button = box->defaultButton();
                if (!button) button = box->button(QMessageBox::Ok);
                button->click();
                return;
            }
        });
        timer.start(5);
    }
};

//! Make the wallet take the node's tip for its own, as a block connection would.
void SyncToTip(interfaces::Node& node, const std::shared_ptr<CWallet>& wallet)
{
    const CBlockIndex* tip{WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip())};
    WITH_LOCK(wallet->cs_wallet, wallet->SetLastBlockProcessed(tip->nHeight, tip->GetBlockHash()));
    SyncUpWallet(wallet, node);
}

//! What one run of the consolidation dialog did.
struct ConsolidationRun {
    std::vector<CTransactionRef> txs;
    QStringList messages;
};

//! Run the consolidation with the dialog as it is set, and check each transaction it made:
//! accepted by the mempool, one output to the address, nothing lost but a fee at the rate
//! the dialog sets.
void RunConsolidation(DusterDialog& dialog, const std::shared_ptr<CWallet>& wallet, const CScript& to, ConsolidationRun& run)
{
    std::vector<Txid> txids;
    boost::signals2::scoped_connection c(wallet->NotifyTransactionChanged.connect([&txids](const Txid& hash, ChangeType status) {
        if (status == CT_NEW) txids.push_back(hash);
    }));
    MessageBoxAnswerer answerer;
    QVERIFY(QMetaObject::invokeMethod(&dialog, "compactBlocks"));
    run.messages = answerer.texts;

    LOCK(wallet->cs_wallet);
    for (const Txid& txid : txids) {
        const wallet::CWalletTx* wtx{wallet->GetWalletTx(txid)};
        QVERIFY(wtx);
        QVERIFY2(wtx->InMempool(), "a consolidation transaction is not in the mempool");
        const CTransaction& tx{*wtx->tx};
        QCOMPARE(tx.vout.size(), size_t{1});
        QVERIFY(tx.vout[0].scriptPubKey == to);
        CAmount in{0};
        for (const CTxIn& txin : tx.vin) {
            const wallet::CWalletTx* prev{wallet->GetWalletTx(txin.prevout.hash)};
            QVERIFY(prev);
            in += prev->tx->vout.at(txin.prevout.n).nValue;
        }
        const CAmount fee{in - tx.vout[0].nValue};
        const CAmount size{GetVirtualTransactionSize(tx)};
        // 1000 per 1000 bytes, the least a 4.x node relays, on a size that allows for the
        // longest signatures
        QVERIFY2(fee >= size && fee <= size + 2 * CAmount(tx.vin.size()), qPrintable(QString("fee %1 for %2 bytes").arg(fee).arg(size)));
        run.txs.push_back(wtx->tx);
    }
}

//! The Consolidate UTXOs dialog: many small coins into one transaction of 500 inputs, and
//! coinbase-sized coins in batches under an amount limit, leaving a locked coin alone.
void TestConsolidateDialog(interfaces::Node& node)
{
    TestChain100Setup test;
    const CScript coinbase_script{GetScriptForRawPubKey(test.coinbaseKey.GetPubKey())};
    for (int i = 0; i < 5; ++i) {
        test.CreateAndProcessBlock({}, coinbase_script);
    }
    auto wallet_loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = wallet_loader.get();
    node.setContext(&test.m_node);
    const std::shared_ptr<CWallet>& wallet = SetupDescriptorsWallet(node, test);
    for (int i = 0; i < 43; ++i) {
        test.CreateAndProcessBlock({}, coinbase_script);
    }
    SyncToTip(node, wallet);

    const CTxDestination dest{PKHash{test.coinbaseKey.GetPubKey()}};
    const CScript to{GetScriptForDestination(dest)};

    // 520 coins of 0.04 AVN each, paid to a key hash as coins on mainnet are
    {
        std::vector<wallet::CRecipient> recipients(520, wallet::CRecipient{dest, COIN / 25, false, CScript{}});
        wallet::CCoinControl coin_control;
        auto res{wallet::CreateTransaction(*wallet, recipients, /*change_pos=*/std::nullopt, coin_control)};
        QVERIFY2(res, "funding transaction");
        wallet->CommitTransaction(res->tx, {}, {});
        test.CreateAndProcessBlock({CMutableTransaction{*res->tx}}, coinbase_script);
        SyncToTip(node, wallet);
    }

    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, wallet, platformStyle.get());
    DusterDialog dialog(platformStyle.get());
    dialog.setModel(mini_gui.walletModel.get());

    auto* min_input = dialog.findChild<BitcoinAmountField*>("minInputAmount");
    auto* max_input = dialog.findChild<BitcoinAmountField*>("maxInputAmount");
    auto* max_batch_amount = dialog.findChild<BitcoinAmountField*>("maxBatchAmount");
    auto* max_per_batch = dialog.findChild<QSpinBox*>("maxUtxosPerBatch");
    auto* max_batches = dialog.findChild<QSpinBox*>("maxBatches");
    auto* address = dialog.findChild<QLineEdit*>("dustAddress");
    auto* table = dialog.findChild<QTableWidget*>("blocksTable");
    QVERIFY(min_input && max_input && max_batch_amount && max_per_batch && max_batches && address && table);
    const auto refresh = [&] { QVERIFY(QMetaObject::invokeMethod(&dialog, "updateBlockList")); };

    // The dialog as it opens: coins of 0.01 to 25 AVN, 500 to a batch, 10,000 AVN to a batch
    QCOMPARE(min_input->value(), COIN / 100);
    QCOMPARE(max_input->value(), 25 * COIN);
    QCOMPARE(max_batch_amount->value(), 10000 * COIN);
    QCOMPARE(max_per_batch->value(), 500);
    QCOMPARE(max_batches->value(), 0);
    refresh();
    QCOMPARE(table->rowCount(), 520);
    address->setText(QString::fromStdString(EncodeDestination(dest)));

    ConsolidationRun small;
    RunConsolidation(dialog, wallet, to, small);
    QCOMPARE(small.txs.size(), size_t{2});
    QCOMPARE(small.txs[0]->vin.size(), size_t{500});
    QCOMPARE(small.txs[1]->vin.size(), size_t{20});
    QVERIFY2(small.messages.last().contains("Processed 2 batches with 520 total UTXOs"), qPrintable(small.messages.join(" | ")));
    // The first batch made a coin of 20 AVN, within the amounts. Unconfirmed, it was left
    // out of the second batch and is not listed.
    QCOMPARE(table->rowCount(), 0);

    // A block takes both
    {
        const CBlock block{test.CreateAndProcessBlock({CMutableTransaction{*small.txs[0]}, CMutableTransaction{*small.txs[1]}}, coinbase_script)};
        QCOMPARE(block.vtx.size(), size_t{3});
        SyncToTip(node, wallet);
        LOCK(wallet->cs_wallet);
        for (const auto& tx : small.txs) QCOMPARE(wallet->GetTxDepthInMainChain(*Assert(wallet->GetWalletTx(tx->GetHash()))), 1);
    }
    refresh();
    QCOMPARE(table->rowCount(), 2);

    // Coinbase coins, 16 to a batch by amount as with block rewards on mainnet. One is locked.
    std::vector<COutPoint> rewards;
    CAmount reward{0};
    {
        LOCK(wallet->cs_wallet);
        for (const auto& [group, coins] : wallet::ListCoins(*wallet)) {
            for (const wallet::COutput& coin : coins) {
                if (!Assert(wallet->GetWalletTx(coin.outpoint.hash))->IsCoinBase()) continue;
                // The block that held the funding transaction paid its fee on top
                if (reward && coin.txout.nValue != reward) continue;
                rewards.push_back(coin.outpoint);
                reward = coin.txout.nValue;
            }
        }
        QVERIFY(rewards.size() > 40);
        QVERIFY(wallet->LockCoin(rewards.front(), /*persist=*/false));
    }
    min_input->setValue(reward - COIN);
    max_input->setValue(reward + COIN);
    max_batch_amount->setValue(16 * reward + COIN);
    refresh();
    // A locked coin is not offered
    QCOMPARE(table->rowCount(), int(rewards.size()) - 1);

    ConsolidationRun large;
    RunConsolidation(dialog, wallet, to, large);
    size_t left{rewards.size() - 1};
    size_t spent{0};
    for (const auto& tx : large.txs) {
        const size_t expected{std::min<size_t>(16, left)};
        QCOMPARE(tx->vin.size(), expected);
        for (const CTxIn& txin : tx->vin) QVERIFY2(txin.prevout != rewards.front(), "the locked coin was spent");
        left -= expected;
        spent += expected;
    }
    QVERIFY2(left < 3, qPrintable(QString("%1 coins left, messages: %2").arg(left).arg(large.messages.join(" | "))));
    QVERIFY2(large.messages.last().contains(QString("Processed %1 batches with %2 total UTXOs").arg(large.txs.size()).arg(spent)), qPrintable(large.messages.join(" | ")));
    {
        LOCK(wallet->cs_wallet);
        QVERIFY(!wallet->IsSpent(rewards.front()));
    }

    std::vector<CMutableTransaction> to_mine;
    for (const auto& tx : large.txs) to_mine.emplace_back(*tx);
    const CBlock block{test.CreateAndProcessBlock(to_mine, coinbase_script)};
    QCOMPARE(block.vtx.size(), large.txs.size() + 1);
    SyncToTip(node, wallet);
    LOCK(wallet->cs_wallet);
    for (const auto& tx : large.txs) QCOMPARE(wallet->GetTxDepthInMainChain(*Assert(wallet->GetWalletTx(tx->GetHash()))), 1);
}

//! The transaction list says what happened to an asset: issued, sent, received, with the
//! amount and the name of the asset, and shows the fee of a transfer that pays no coins.
void TestAssetHistory(interfaces::Node& node)
{
    TestChain100Setup test;
    const CScript coinbase_script{GetScriptForRawPubKey(test.coinbaseKey.GetPubKey())};
    for (int i = 0; i < 5; ++i) {
        test.CreateAndProcessBlock({}, coinbase_script);
    }
    auto wallet_loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = wallet_loader.get();
    node.setContext(&test.m_node);
    const std::shared_ptr<CWallet>& wallet = SetupDescriptorsWallet(node, test);

    // One decimal
    IssueAsset(node, test, wallet, CNewAsset{"HISTORY", 1000 * COIN, 1, 0, 0, ""});

    // 100.5 of it to an address of somebody else
    const std::string elsewhere{EncodeDestination(PKHash{GenerateRandomKey().GetPubKey()})};
    {
        wallet::CCoinControl coin_control;
        std::pair<int, std::string> error;
        CTransactionRef tx;
        CAmount fee{0};
        std::string txid;
        std::vector<std::pair<CAssetTransfer, std::string>> transfers;
        transfers.emplace_back(CAssetTransfer{"HISTORY", 100 * COIN + COIN / 2}, elsewhere);
        QVERIFY2(wallet::CreateTransferAssetTransaction(*wallet, coin_control, transfers, "", error, tx, fee), error.second.c_str());
        QVERIFY2(wallet::SendAssetTransaction(*wallet, tx, error, txid), error.second.c_str());
        test.CreateAndProcessBlock({CMutableTransaction{*tx}}, coinbase_script);
        SyncToTip(node, wallet);
    }

    // 10 of it to an address of this wallet
    std::string internal_txid;
    {
        wallet::CCoinControl coin_control;
        std::pair<int, std::string> error;
        CTransactionRef tx;
        CAmount fee{0};
        std::vector<std::pair<CAssetTransfer, std::string>> transfers;
        transfers.emplace_back(CAssetTransfer{"HISTORY", 10 * COIN}, EncodeDestination(PKHash{test.coinbaseKey.GetPubKey()}));
        QVERIFY2(wallet::CreateTransferAssetTransaction(*wallet, coin_control, transfers, "", error, tx, fee), error.second.c_str());
        QVERIFY2(wallet::SendAssetTransaction(*wallet, tx, error, internal_txid), error.second.c_str());
        test.CreateAndProcessBlock({CMutableTransaction{*tx}}, coinbase_script);
        SyncToTip(node, wallet);
    }

    // 3 of it to somebody else, with the rest returned to a receiving address of the wallet,
    // as releases before 5.0.7 returned the change of an asset
    {
        wallet::CCoinControl coin_control;
        std::pair<int, std::string> error;
        CTransactionRef tx;
        CAmount fee{0};
        std::string txid;
        std::vector<std::pair<CAssetTransfer, std::string>> transfers;
        transfers.emplace_back(CAssetTransfer{"HISTORY", 3 * COIN}, elsewhere);
        coin_control.destAssetChange = PKHash{test.coinbaseKey.GetPubKey()};
        QVERIFY2(wallet::CreateTransferAssetTransaction(*wallet, coin_control, transfers, "", error, tx, fee), error.second.c_str());
        QVERIFY2(wallet::SendAssetTransaction(*wallet, tx, error, txid), error.second.c_str());
        test.CreateAndProcessBlock({CMutableTransaction{*tx}}, coinbase_script);
        SyncToTip(node, wallet);
    }

    // 5 of it to an address of this wallet, with the rest returned to another receiving
    // address, as releases before 5.0.7 did: the change cannot be told from the transfer
    std::string self_with_change_txid;
    CAmount self_with_change_total{0};
    {
        wallet::CCoinControl coin_control;
        std::pair<int, std::string> error;
        CTransactionRef tx;
        CAmount fee{0};
        std::vector<std::pair<CAssetTransfer, std::string>> transfers;
        transfers.emplace_back(CAssetTransfer{"HISTORY", 5 * COIN}, EncodeDestination(PKHash{test.coinbaseKey.GetPubKey()}));
        const auto receiving{wallet->GetNewDestination(OutputType::LEGACY, "")};
        QVERIFY(receiving);
        coin_control.destAssetChange = *receiving;
        QVERIFY2(wallet::CreateTransferAssetTransaction(*wallet, coin_control, transfers, "", error, tx, fee), error.second.c_str());
        QVERIFY2(wallet::SendAssetTransaction(*wallet, tx, error, self_with_change_txid), error.second.c_str());
        // Both of its outputs of the asset come to the wallet; which coin it spends is up to
        // coin selection
        for (const CTxOut& out : tx->vout) {
            CAssetOutputEntry entry;
            if (out.scriptPubKey.IsAssetScript() && GetAssetData(out.scriptPubKey, entry) && entry.assetName == "HISTORY") {
                self_with_change_total += entry.nAmount;
            }
        }
        QVERIFY(self_with_change_total > 5 * COIN);
        test.CreateAndProcessBlock({CMutableTransaction{*tx}}, coinbase_script);
        SyncToTip(node, wallet);
    }

    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, wallet, platformStyle.get());
    TransactionTableModel* table{mini_gui.walletModel->getTransactionTableModel()};

    // Type and amount of every row, without the thin spaces between thousands
    QStringList rows;
    QStringList internal_rows;
    QStringList self_with_change_rows;
    for (int row = 0; row < table->rowCount({}); ++row) {
        const QModelIndex index{table->index(row, TransactionTableModel::Type)};
        const QString type{index.data().toString()};
        if (type == "Mined") continue;
        const QModelIndex amount_index{table->index(row, TransactionTableModel::Amount)};
        const QString amount{amount_index.data().toString().remove(QChar(0x2009))};
        rows << type + ": " + amount;
        const std::string row_txid{index.data(TransactionTableModel::TxHashRole).toString().toStdString()};
        if (row_txid == internal_txid) internal_rows << rows.back();
        if (row_txid == self_with_change_txid) self_with_change_rows << rows.back();
        // What leaves the wallet is red, in coins or in an asset, and nothing else is
        const QVariant colour{amount_index.data(Qt::ForegroundRole)};
        QCOMPARE(colour.isValid(), amount.startsWith('-'));
        if (colour.isValid()) QVERIFY(colour.value<QColor>().red() > 2 * colour.value<QColor>().green());
        // The address column is left to the theme; the overview asks for its colour apart
        const QModelIndex address_index{table->index(row, TransactionTableModel::ToAddress)};
        QVERIFY(!address_index.data(Qt::ForegroundRole).isValid());
        if (type == "Asset sent to") {
            QVERIFY(address_index.data().toString().contains(QString::fromStdString(elsewhere)));
            QVERIFY(address_index.data(TransactionTableModel::AddressColorRole).isValid());
        }
        if (type == "Asset sent to" && amount.startsWith("-100.5")) {
            // What the balloon and the overview show for the row
            QCOMPARE(index.data(TransactionTableModel::AssetAmountTextRole).toString().remove(QChar(0x2009)), QString{"-100.5 HISTORY"});
        } else if (type == "Asset sent to yourself" && row_txid == internal_txid) {
            QCOMPARE(index.data(TransactionTableModel::AssetAmountTextRole).toString(), QString{"10 HISTORY"});
            // The details name the asset, where it went and what came back as change
            const QString details{index.data(TransactionTableModel::LongDescriptionRole).toString()};
            QVERIFY2(details.contains("<b>Asset:</b> Transfers 10.00000000 HISTORY to " + QString::fromStdString(EncodeDestination(PKHash{test.coinbaseKey.GetPubKey()})) + " (own address)<br>"), qPrintable(details));
            QVERIFY2(details.contains("Transfers 889.50000000 HISTORY to "), qPrintable(details));
            QCOMPARE(details.count("(change)<br>"), 1);
        } else if (!type.startsWith("Asset")) {
            QVERIFY(index.data(TransactionTableModel::AssetAmountTextRole).toString().isEmpty());
        }
    }
    const QString all{rows.join(" | ")};
    QVERIFY2(rows.contains("Asset issued: 1000 HISTORY"), qPrintable(all));
    QVERIFY2(rows.contains("Asset issued: 1 HISTORY!"), qPrintable(all));
    QVERIFY2(rows.contains("Asset sent to: -100.5 HISTORY"), qPrintable(all));
    QVERIFY2(rows.contains("Asset sent to: -3 HISTORY"), qPrintable(all));
    // The 899.5 that came back as change is no row
    QVERIFY2(!all.contains("899.5"), qPrintable(all));
    // An asset sent to an address of the wallet has a row that says so, and its fee beside it
    QCOMPARE(internal_rows.size(), 2);
    QVERIFY2(internal_rows.contains("Asset sent to yourself: 10 HISTORY"), qPrintable(all));
    QVERIFY2(internal_rows.filter("Transaction fee: -0.0").size() == 1, qPrintable(all));
    // What comes back beside a transfer to somebody else is change, also at a receiving address
    QCOMPARE(rows.filter("Asset sent to yourself").size(), 2);
    QCOMPARE(rows.filter("Transaction fee: -").size(), 4);
    // A transfer to oneself with its change at a receiving address is one row for the asset,
    // with the transfer and its change together, and the fee
    QCOMPARE(self_with_change_rows.size(), 2);
    const QString merged{"Asset sent to yourself: " + QString::number(static_cast<double>(self_with_change_total) / COIN) + " HISTORY"};
    QVERIFY2(self_with_change_rows.contains(merged), qPrintable(merged + " not in " + self_with_change_rows.join(" | ")));
    QCOMPARE(self_with_change_rows.filter("Transaction fee: -0.0").size(), 1);

    // The type column shows the longest type
    QTableView* view{mini_gui.transactionView.findChild<QTableView*>("transactionView")};
    QVERIFY(view->columnWidth(TransactionTableModel::Type) > view->fontMetrics().horizontalAdvance("Asset sent to yourself"));
    // The coins burned for the issue are a payment in coins, and it carries the fee. The
    // change of the issue is change: no payment to an address of the wallet, and none back.
    QCOMPARE(rows.filter("Sent to: -500.0").size(), 1);
    QVERIFY2(!rows.contains("Sent to: -500.00000000"), qPrintable(all));
    QCOMPARE(rows.filter("Sent to: ").size(), 1);
    QVERIFY2(rows.filter("Received with").isEmpty(), qPrintable(all));

    // The list sorts by date in the order of the date column's sort text
    TransactionFilterProxy proxy;
    proxy.setSourceModel(table);
    proxy.setSortRole(Qt::EditRole);
    proxy.sort(TransactionTableModel::Date, Qt::DescendingOrder);
    const int all_rows{table->rowCount({})};
    QCOMPARE(proxy.rowCount(), all_rows);
    QStringList keys;
    int mined{0};
    for (int row = 0; row < proxy.rowCount(); ++row) {
        keys << proxy.index(row, TransactionTableModel::Date).data(Qt::EditRole).toString();
        if (proxy.index(row, TransactionTableModel::Type).data().toString() == "Mined") ++mined;
    }
    QStringList sorted{keys};
    std::sort(sorted.begin(), sorted.end(), std::greater<>());
    QCOMPARE(keys, sorted);

    // Each filter turns down what it did before, alone and beside another
    QVERIFY(mined > 0 && mined < all_rows);
    proxy.setTypeFilter(TransactionFilterProxy::TYPE(TransactionRecord::Generated));
    QCOMPARE(proxy.rowCount(), mined);
    proxy.setTypeFilter(TransactionFilterProxy::ALL_TYPES);
    proxy.setSearchString(QString::fromStdString(elsewhere).toUpper());
    QCOMPARE(proxy.rowCount(), 2);
    proxy.setSearchString(QString::fromStdString(internal_txid));
    QCOMPARE(proxy.rowCount(), 2);
    proxy.setSearchString("somebody");
    QCOMPARE(proxy.rowCount(), 0);
    wallet->SetAddressBook(DecodeDestination(elsewhere), "Somebody else", wallet::AddressPurpose::SEND);
    proxy.setSearchString("somebody else");
    QCOMPARE(proxy.rowCount(), 2);
    proxy.setTypeFilter(TransactionFilterProxy::TYPE(TransactionRecord::Generated));
    QCOMPARE(proxy.rowCount(), 0);
    proxy.setTypeFilter(TransactionFilterProxy::ALL_TYPES);
    proxy.setSearchString("");
    QCOMPARE(proxy.rowCount(), all_rows);
    proxy.setMinAmount(400 * COIN);
    QCOMPARE(proxy.rowCount(), mined + 1); // the coins burned for the issue
    proxy.setMinAmount(0);
    proxy.setDateRange(QDateTime::currentDateTime().addYears(1), std::nullopt);
    QCOMPARE(proxy.rowCount(), 0);
    proxy.setDateRange(std::nullopt, QDateTime::currentDateTime().addYears(1));
    QCOMPARE(proxy.rowCount(), all_rows);
    proxy.setDateRange(std::nullopt, std::nullopt);
    proxy.setShowInactive(false);
    QCOMPARE(proxy.rowCount(), all_rows);
}

} // namespace

void WalletTests::assetHistoryTests()
{
#ifdef Q_OS_MACOS
    if (QApplication::platformName() == "minimal") return; // as walletTests()
#endif
    TestAssetHistory(m_node);
}

void WalletTests::consolidateDialogTests()
{
#ifdef Q_OS_MACOS
    if (QApplication::platformName() == "minimal") return; // as walletTests()
#endif
    TestConsolidateDialog(m_node);
}

void WalletTests::assetAmountFieldTests()
{
    // An amount of an asset is shown and taken with the decimals the asset has
    AssetAmountField field;
    auto* edit = field.findChild<QLineEdit*>();
    QVERIFY(edit);
    bool valid{false};

    field.setUnit(2);
    field.setValue(5 * COIN);
    QCOMPARE(edit->text(), QString("5.00"));
    edit->setText("1.23");
    QCOMPARE(field.value(&valid), CAmount{123000000});
    QVERIFY(valid);
    edit->setText("1.234");
    field.value(&valid);
    QVERIFY(!valid);

    field.setUnit(0);
    field.setValue(7 * COIN);
    QCOMPARE(edit->text(), QString("7"));
    edit->setText("7.5");
    field.value(&valid);
    QVERIFY(!valid);

    field.setUnit(8);
    field.setValue(1);
    QCOMPARE(edit->text(), QString("0.00000001"));
    QCOMPARE(field.value(&valid), CAmount{1});
    QVERIFY(valid);

    // The largest amount an asset can have, with and without decimals
    field.setValue(MAX_MONEY - 1);
    QCOMPARE(field.value(&valid), MAX_MONEY - 1);
    QVERIFY(valid);
    field.setUnit(0);
    field.setValue(MAX_MONEY);
    QCOMPARE(field.value(&valid), MAX_MONEY);
    QVERIFY(valid);
}

void WalletTests::createAssetDialogTests()
{
#ifdef Q_OS_MACOS
    if (QApplication::platformName() == "minimal") return; // as walletTests()
#endif
    TestCreateAssetDialog(m_node);
}

void WalletTests::assetPSBTTests()
{
#ifdef Q_OS_MACOS
    if (QApplication::platformName() == "minimal") return; // as walletTests()
#endif
    TestAssetPSBT(m_node);
}

void WalletTests::myRestrictedListTests()
{
#ifdef Q_OS_MACOS
    if (QApplication::platformName() == "minimal") return; // as walletTests()
#endif
    TestMyRestrictedList(m_node);
}

void WalletTests::walletTests()
{
#ifdef Q_OS_MACOS
    if (QApplication::platformName() == "minimal") {
        // Disable for mac on "minimal" platform to avoid crashes inside the Qt
        // framework when it tries to look up unimplemented cocoa functions,
        // and fails to handle returned nulls
        // (https://bugreports.qt.io/browse/QTBUG-49686).
        qWarning() << "Skipping WalletTests on mac build with 'minimal' platform set due to Qt bugs. To run AppTests, invoke "
                      "with 'QT_QPA_PLATFORM=cocoa test_bitcoin-qt' on mac, or else use a linux or windows build.";
        return;
    }
#endif
    TestGUI(m_node);
}
