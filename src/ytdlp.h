#pragma once
#include <QString>

// LangPlayer never bundles or downloads yt-dlp. Online videos (YouTube etc.) play through
// mpv's yt-dlp hook using the yt-dlp the user installed on their own computer.
namespace YtDlp {
// Absolute path of the user's yt-dlp, or empty when none is installed. Searches
// LANGPLAYER_YTDLP_PATH, then PATH, then the usual install locations a GUI app's
// PATH often misses (Homebrew, ~/.local/bin, Scoop/Chocolatey/winget, pip Scripts).
QString find();
// True for links that need yt-dlp (video pages), false for direct media files.
bool needsYtDlp(const QString &url);
} // namespace YtDlp
