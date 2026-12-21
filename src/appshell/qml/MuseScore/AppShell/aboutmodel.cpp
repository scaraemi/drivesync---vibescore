/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "aboutmodel.h"

#include "translation.h"

#include "app_config.h"

#include <QApplication>
#include <QClipboard>
#include <QUrl>

using namespace mu::appshell;

AboutModel::AboutModel(QObject* parent)
    : QObject(parent), muse::Contextable(muse::iocCtxForQmlObject(this))
{
}

QString AboutModel::museScoreVersion() const
{
    QString version = QString::fromStdString(configuration()->museScoreVersion());
    return application()->unstable()
           ? muse::qtrc("appshell/about", "Unstable prerelease for %1").arg(version)
           : version;
}

QString AboutModel::museScoreRevision() const
{
    return QString::fromStdString(configuration()->museScoreRevision());
}

QVariantMap AboutModel::museScoreUrl() const
{
    QUrl museScoreUrl(QString::fromStdString(configuration()->museScoreUrl()));
    return makeUrl(museScoreUrl, false);
}

QVariantMap AboutModel::museScoreForumUrl() const
{
    QUrl museScoreForumUrl(QString::fromStdString(configuration()->museScoreForumUrl()));
    return makeUrl(museScoreForumUrl);
}

QVariantMap AboutModel::museScoreContributionUrl() const
{
    QUrl museScoreContributionUrl(QString::fromStdString(configuration()->museScoreContributionUrl()));
    return makeUrl(museScoreContributionUrl);
}

QVariantMap AboutModel::museScorePrivacyPolicyUrl() const
{
    QUrl museScorePrivacyPolicyUrl(QString::fromStdString(updateConfiguration()->museScorePrivacyPolicyUrl()));
    return makeUrl(museScorePrivacyPolicyUrl);
}

QVariantMap AboutModel::musicXMLLicenseUrl() const
{
    QUrl musicXMLLicenseUrl(QString::fromStdString(configuration()->musicXMLLicenseUrl()));
    return makeUrl(musicXMLLicenseUrl);
}

QVariantMap AboutModel::musicXMLLicenseDeedUrl() const
{
    QUrl musicXMLLicenseDeedUrl(QString::fromStdString(configuration()->musicXMLLicenseDeedUrl()));
    return makeUrl(musicXMLLicenseDeedUrl);
}

void AboutModel::copyRevisionToClipboard() const
{
    QApplication::clipboard()->setText(
        QString("OS: %1, Arch.: %2, MuseScore Studio version (%3-bit): %4-%5, revision: github-musescore-musescore-%6")
        .arg(QSysInfo::prettyProductName()
             + ((QSysInfo::productType() == "windows" && (QSysInfo::productVersion() == "10" || QSysInfo::productVersion() == "11"))
                ? " or later" : ""))
        .arg(QSysInfo::currentCpuArchitecture())
        .arg(QSysInfo::WordSize)
        .arg(application()->version().toString())
        .arg(application()->build())
        .arg(application()->revision()));
}

void AboutModel::toggleDevMode()
{
    globalConfiguration()->setDevModeEnabled(!globalConfiguration()->devModeEnabled());
}

bool AboutModel::isRebranded() const
{
#ifdef VS_BRAND_NAME
    return true;
#else
    return false;
#endif
}

QString AboutModel::appName() const
{
#ifdef VS_BRAND_NAME
    return QString(VS_BRAND_NAME);
#else
    return QString("MuseScore Studio");
#endif
}

QString AboutModel::appVersion() const
{
#ifdef VS_BRAND_VERSION
    return QString(VS_BRAND_VERSION);
#else
    return museScoreVersion();
#endif
}

QString AboutModel::basedOnNotice() const
{
#ifdef VS_BRAND_NAME
    // The upstream name is an argument: translated texts get "MuseScore Studio" replaced with the app's name
    //: %1 is the name of the app, %2 the name and version of the app it is based on (e.g. "MuseScore Studio 4.7.5")
    const QString basedOn = QStringLiteral("VibeScore (MuseScore Studio %1)").arg(application()->version().toString().toQString());
    return muse::qtrc("appshell/about", "%1 is based on %2. It is an independent project, "
                                        "not affiliated with or endorsed by Muse Group or MuseScore Limited.")
           .arg(QString(VS_BRAND_NAME), basedOn);
#else
    return QString();
#endif
}

QVariantMap AboutModel::sourceUrl() const
{
#ifdef VS_BRAND_SOURCE_URL
    return makeUrl(QUrl(QString(VS_BRAND_SOURCE_URL)));
#else
    return museScoreContributionUrl();
#endif
}

QVariantMap AboutModel::supportUrl() const
{
#ifdef VS_BRAND_SUPPORT_URL
    return makeUrl(QUrl(QString(VS_BRAND_SUPPORT_URL)));
#else
    return museScoreForumUrl();
#endif
}

QVariantMap AboutModel::makeUrl(const QUrl& url, bool showPath) const
{
    QVariantMap urlMap;
    urlMap["url"] = url.toString();
    urlMap["displayName"] = showPath ? url.host() + url.path() : url.host();

    return urlMap;
}
