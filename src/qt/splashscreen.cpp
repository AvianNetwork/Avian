// Copyright (c) 2011-2022 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bitcoin-build-config.h> // IWYU pragma: keep

#include <qt/splashscreen.h>

#include <clientversion.h>
#include <common/system.h>
#include <interfaces/handler.h>
#include <interfaces/node.h>
#include <interfaces/wallet.h>
#include <qt/guiutil.h>
#include <qt/networkstyle.h>
#include <qt/walletmodel.h>
#include <util/translation.h>

#include <functional>

#include <algorithm>

#include <QApplication>
#include <QCloseEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QRegularExpression>
#include <QScreen>

namespace {
// Layout, in device independent pixels. The logomark is drawn as supplied: upright, in its
// own proportions and colours. Its file is a square with the eagle on about four fifths of
// the height, and nothing else comes closer to the eagle than about four fifths of its height.
constexpr int WIDTH{480};
constexpr int HEIGHT{452};
constexpr int MARGIN{32};
constexpr int MARK_BOX{136};
constexpr int MARK_TOP{70};
constexpr int TITLE_BASELINE{302};
constexpr int VERSION_BASELINE{323};
constexpr int BAR_TOP{350};
constexpr int BAR_WIDTH{320};
constexpr int BAR_HEIGHT{4};
constexpr int MESSAGE_TOP{362};
constexpr int HINT_TOP{382};
constexpr int COPYRIGHT_TOP{404};

QFont SplashFont(int pixel_size, bool bold = false)
{
    // The typeface of the Avian brand
    QFont font{"Inter"};
    font.setPixelSize(pixel_size);
    font.setBold(bold);
    return font;
}
} // namespace

SplashScreen::Look SplashScreen::LookFor(bool mainnet)
{
    // Avian brand palette
    const QColor mint{0x34, 0xf5, 0xc6};
    const QColor turquoise{0x34, 0xe2, 0xd5};
    const QColor teal{0x19, 0x82, 0x7a};
    const QColor slate{0x2a, 0x73, 0x7f};
    const QColor ink{0x16, 0x23, 0x2a};
    const QColor ink_soft{0x4d, 0x5e, 0x68};
    const QColor line{0xdd, 0xe5, 0xe8};
    const QColor testnet_blue{0x3a, 0x33, 0xbd};

    if (!mainnet) {
        // The test networks have the blue eagle, on white, and no teal beside it
        return {Qt::white, Qt::white, ink, ink_soft, line, testnet_blue, testnet_blue, ":/icons/logomark_testnet"};
    }
    // The white eagle on a field of teal to slate; the bar runs from turquoise to mint.
    // Both are gradient pairings of the brand.
    return {teal, slate, Qt::white, QColor{255, 255, 255, 205}, QColor{255, 255, 255, 60}, turquoise, mint, ":/icons/logomark_white"};
}


SplashScreen::SplashScreen(const NetworkStyle* networkStyle)
    : QWidget()
{
    const qreal device_pixel_ratio{static_cast<QGuiApplication*>(QCoreApplication::instance())->devicePixelRatio()};

    const QString title_text{CLIENT_NAME};
    const QString version_text{QString("Version %1").arg(QString::fromStdString(FormatFullVersion()))};
    const QString copyright_text{QString::fromUtf8(CopyrightHolders("\xc2\xA9 ").c_str())};
    const QString& title_add_text{networkStyle->getTitleAddText()};
    m_look = LookFor(/*mainnet=*/title_add_text.isEmpty());

    QFontDatabase::addApplicationFont(":/fonts/inter-regular");
    QFontDatabase::addApplicationFont(":/fonts/inter-bold");

    pixmap = QPixmap(QSize(WIDTH, HEIGHT) * device_pixel_ratio);
    pixmap.setDevicePixelRatio(device_pixel_ratio);

    QPainter painter(&pixmap);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);

    QLinearGradient field(0, 0, WIDTH, HEIGHT);
    field.setColorAt(0, m_look.background_from);
    field.setColorAt(1, m_look.background_to);
    painter.fillRect(QRect(0, 0, WIDTH, HEIGHT), field);

    const QPixmap logomark(m_look.logomark);
    painter.drawPixmap(QRectF((WIDTH - MARK_BOX) / 2.0, MARK_TOP, MARK_BOX, MARK_BOX), logomark, QRectF(logomark.rect()));

    const int text_width{WIDTH - 2 * MARGIN};
    painter.setPen(m_look.text);
    painter.setFont(SplashFont(30, /*bold=*/true));
    painter.drawText(QRect(MARGIN, TITLE_BASELINE - 40, text_width, 50), Qt::AlignHCenter | Qt::AlignBaseline | Qt::TextSingleLine, title_text);

    // The version of a build between releases is long: reduce the size until it fits
    painter.setPen(m_look.text_soft);
    int version_size{12};
    while (version_size > 7 && GUIUtil::TextWidth(QFontMetrics{SplashFont(version_size)}, version_text) > text_width) --version_size;
    painter.setFont(SplashFont(version_size));
    painter.drawText(QRect(MARGIN, VERSION_BASELINE - 20, text_width, 30), Qt::AlignHCenter | Qt::AlignBaseline | Qt::TextSingleLine, version_text);

    painter.setFont(SplashFont(10));
    painter.drawText(QRect(MARGIN, COPYRIGHT_TOP, text_width, HEIGHT - COPYRIGHT_TOP), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, copyright_text);

    // The name of a network other than the main one, top right
    if (!title_add_text.isEmpty()) {
        QString network{title_add_text};
        network.remove('[').remove(']');
        QFont badge_font{SplashFont(10, /*bold=*/true)};
        badge_font.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
        const QString badge_text{network.toUpper()};
        const int badge_width{GUIUtil::TextWidth(QFontMetrics{badge_font}, badge_text) + 20};
        const QRect badge(WIDTH - 16 - badge_width, 16, badge_width, 22);
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_look.bar_from);
        painter.drawRoundedRect(badge, 11, 11);
        painter.setPen(Qt::white);
        painter.setFont(badge_font);
        painter.drawText(badge, Qt::AlignCenter, badge_text);
    }

    painter.end();

    // Set window title
    setWindowTitle(title_text + " " + title_add_text);

    // Resize window and move to center of desktop, disallow resizing
    const QRect r(QPoint(), QSize(WIDTH, HEIGHT));
    resize(r.size());
    setFixedSize(r.size());
    move(QGuiApplication::primaryScreen()->geometry().center() - r.center());

    installEventFilter(this);

    GUIUtil::handleCloseWindowShortcut(this);
}

SplashScreen::~SplashScreen()
{
    if (m_node) unsubscribeFromCoreSignals();
}

void SplashScreen::setNode(interfaces::Node& node)
{
    assert(!m_node);
    m_node = &node;
    subscribeToCoreSignals();
    if (m_shutdown) m_node->startShutdown();
}

void SplashScreen::shutdown()
{
    m_shutdown = true;
    if (m_node) m_node->startShutdown();
}

bool SplashScreen::eventFilter(QObject * obj, QEvent * ev) {
    if (ev->type() == QEvent::KeyPress) {
        QKeyEvent *keyEvent = static_cast<QKeyEvent *>(ev);
        if (keyEvent->key() == Qt::Key_Q) {
            shutdown();
        }
    }
    return QObject::eventFilter(obj, ev);
}

static void InitMessage(SplashScreen *splash, const std::string &message)
{
    bool invoked = QMetaObject::invokeMethod(splash, "showMessage",
        Qt::QueuedConnection,
        Q_ARG(QString, QString::fromStdString(message)));
    assert(invoked);
}

static void ShowProgress(SplashScreen *splash, const std::string &title, int nProgress, bool resume_possible)
{
    bool invoked = QMetaObject::invokeMethod(splash, "showProgress",
        Qt::QueuedConnection,
        Q_ARG(QString, QString::fromStdString(title)),
        Q_ARG(QString, resume_possible ? SplashScreen::tr("(press q to shutdown and continue later)")
                                       : SplashScreen::tr("press q to shutdown")),
        Q_ARG(int, nProgress));
    assert(invoked);
}

void SplashScreen::subscribeToCoreSignals()
{
    // Connect signals to client
    m_handler_init_message = m_node->handleInitMessage(std::bind(InitMessage, this, std::placeholders::_1));
    m_handler_show_progress = m_node->handleShowProgress(std::bind(ShowProgress, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
    m_handler_init_wallet = m_node->handleInitWallet([this]() { handleLoadWallet(); });
}

void SplashScreen::handleLoadWallet()
{
#ifdef ENABLE_WALLET
    if (!WalletModel::isWalletEnabled()) return;
    m_handler_load_wallet = m_node->walletLoader().handleLoadWallet([this](std::unique_ptr<interfaces::Wallet> wallet) {
        m_connected_wallet_handlers.emplace_back(wallet->handleShowProgress(std::bind(ShowProgress, this, std::placeholders::_1, std::placeholders::_2, false)));
        m_connected_wallets.emplace_back(std::move(wallet));
    });
#endif
}

void SplashScreen::unsubscribeFromCoreSignals()
{
    // Disconnect signals from client
    m_handler_init_message->disconnect();
    m_handler_show_progress->disconnect();
    for (const auto& handler : m_connected_wallet_handlers) {
        handler->disconnect();
    }
    m_connected_wallet_handlers.clear();
    m_connected_wallets.clear();
}

void SplashScreen::showMessage(const QString& message)
{
    // A message of several lines shows its first line, and the rest below it
    const qsizetype line_end{message.indexOf('\n')};
    m_message = line_end < 0 ? message : message.left(line_end);
    m_hint = line_end < 0 ? QString{} : message.mid(line_end + 1).simplified();
    static const QRegularExpression percentage{QStringLiteral("(\\d{1,3})\\s*%\\s*$")};
    const QRegularExpressionMatch match{percentage.match(m_message)};
    m_progress = match.hasMatch() ? std::min(match.captured(1).toInt(), 100) : -1;
    update();
}

void SplashScreen::showProgress(const QString& title, const QString& hint, int progress)
{
    m_progress = std::clamp(progress, 0, 100);
    m_message = QString("%1 %2%").arg(title).arg(m_progress);
    m_hint = hint;
    update();
}

void SplashScreen::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    painter.drawPixmap(0, 0, pixmap);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);

    const QRectF track((WIDTH - BAR_WIDTH) / 2.0, BAR_TOP, BAR_WIDTH, BAR_HEIGHT);
    painter.setPen(Qt::NoPen);
    painter.setBrush(m_look.track);
    painter.drawRoundedRect(track, BAR_HEIGHT / 2.0, BAR_HEIGHT / 2.0);
    if (m_progress > 0) {
        QLinearGradient fill(track.topLeft(), track.topRight());
        fill.setColorAt(0, m_look.bar_from);
        fill.setColorAt(1, m_look.bar_to);
        painter.setBrush(fill);
        QRectF done{track};
        done.setWidth(std::max<qreal>(BAR_HEIGHT, track.width() * m_progress / 100.0));
        painter.drawRoundedRect(done, BAR_HEIGHT / 2.0, BAR_HEIGHT / 2.0);
    }

    const int text_width{WIDTH - 2 * MARGIN};
    const QFont message_font{SplashFont(13)};
    painter.setFont(message_font);
    painter.setPen(m_look.text);
    painter.drawText(QRect(MARGIN, MESSAGE_TOP, text_width, 20), Qt::AlignHCenter | Qt::AlignVCenter | Qt::TextSingleLine,
                     QFontMetrics{message_font}.elidedText(m_message, Qt::ElideRight, text_width));
    if (!m_hint.isEmpty()) {
        const QFont hint_font{SplashFont(11)};
        painter.setFont(hint_font);
        painter.setPen(m_look.text_soft);
        painter.drawText(QRect(MARGIN, HINT_TOP, text_width, 16), Qt::AlignHCenter | Qt::AlignVCenter | Qt::TextSingleLine,
                         QFontMetrics{hint_font}.elidedText(m_hint, Qt::ElideRight, text_width));
    }
}

void SplashScreen::closeEvent(QCloseEvent *event)
{
    shutdown(); // allows an "emergency" shutdown during startup
    event->ignore();
}
