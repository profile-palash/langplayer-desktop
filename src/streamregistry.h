#pragma once

#include <QString>

#include <memory>

class MkvTap;
struct mpv_stream_cb_info;

// mpv opens "lpstream://<id>" URIs through these callbacks (mpv_stream_cb_add_ro). The bytes come
// from a local file or an HTTP Range reader, and every byte mpv reads is also fed to the MkvTap.
namespace StreamRegistry {

constexpr const char *kProtocol = "lpstream";

// Registers a source and returns the URI to hand to mpv's loadfile.
QString add(const QString &location, bool isUrl, std::shared_ptr<MkvTap> tap);
void remove(const QString &uri);
// The last open/read error of a registered stream, for messages when mpv gives up.
QString lastError(const QString &uri);

int openCallback(void *userData, char *uri, mpv_stream_cb_info *info);

} // namespace StreamRegistry
