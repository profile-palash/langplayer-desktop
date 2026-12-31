#include "network.h"

#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QPointer>

namespace Network {

QNetworkAccessManager *shared()
{
    // QPointer so a recreated application object gets a fresh
    // manager instead of a dangling pointer to the old one.
    static QPointer<QNetworkAccessManager> manager;
    if (!manager) {
        manager = new QNetworkAccessManager(QCoreApplication::instance());
        // Downloads follow redirects only to equally safe schemes
        // (https -> https), as the speech-model download already did.
        manager->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    }
    return manager;
}

} // namespace Network
