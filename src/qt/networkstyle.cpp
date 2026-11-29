// Copyright (c) 2014-2021 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/networkstyle.h>

#include <qt/guiconstants.h>

#include <tinyformat.h>
#include <util/chaintype.h>

#include <QApplication>

static const struct {
    const ChainType networkId;
    const char *appName;
    const char *icon;
} network_styles[] = {
    {ChainType::MAIN, QAPP_APP_NAME_DEFAULT, ":/icons/bitcoin"},
    {ChainType::TESTNET, QAPP_APP_NAME_TESTNET, ":/icons/avian_testnet"},
    {ChainType::TESTNET4, QAPP_APP_NAME_TESTNET4, ":/icons/avian_testnet"},
    {ChainType::SIGNET, QAPP_APP_NAME_SIGNET, ":/icons/avian_testnet"},
    {ChainType::REGTEST, QAPP_APP_NAME_REGTEST, ":/icons/avian_testnet"},
};

// titleAddText needs to be const char* for tr()
NetworkStyle::NetworkStyle(const QString &_appName, const char *icon, const char *_titleAddText):
    appName(_appName),
    titleAddText(qApp->translate("SplashScreen", _titleAddText))
{
    // The test networks have an icon of their own: the logo is not to be recoloured.
    const QPixmap pixmap(icon);

    appIcon             = QIcon(pixmap);
    trayAndWindowIcon   = QIcon(pixmap.scaled(QSize(256,256), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

const NetworkStyle* NetworkStyle::instantiate(const ChainType networkId)
{
    std::string titleAddText = networkId == ChainType::MAIN ? "" : strprintf("[%s]", ChainTypeToString(networkId));
    for (const auto& network_style : network_styles) {
        if (networkId == network_style.networkId) {
            return new NetworkStyle(
                    network_style.appName,
                    network_style.icon,
                    titleAddText.c_str());
        }
    }
    return nullptr;
}
