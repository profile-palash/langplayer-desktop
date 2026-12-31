#pragma once

class QNetworkAccessManager;

// One shared network manager for add-on, dictionary and speech-model
// downloads (#183). Allocating a QNetworkAccessManager per download or
// registry check threw away its connection/TLS/DNS pools every time and
// left a manager (plus pools) alive for every check still in flight.
// The shared manager lives as long as the application, so connections
// are reused and nothing accumulates over a long session.
namespace Network {

// The shared manager, created on first use and parented to the
// application object. Never delete it; replies are still owned by the
// caller and must be deleteLater()'d as before.
QNetworkAccessManager *shared();

} // namespace Network
