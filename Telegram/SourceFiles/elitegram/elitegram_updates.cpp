#include "elitegram/elitegram_updates.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "core/version.h"
#include "elitegram/elitegram_update_manifest.h"
#include "settings.h"

#if defined Q_OS_WIN && defined _M_X64
#include "elitegram/elitegram_update_install_win.h"

#include <windows.h>
#endif

#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>

#include <memory>

namespace Elitegram::Updates {
namespace {

constexpr auto kAutomatic = "elitegram.desktop.auto_update_check";
constexpr auto kFeedLimit = 96 * 1024;
constexpr auto kPollMilliseconds = 6 * 60 * 60 * 1000;

[[nodiscard]] QString Repository() {
	return u"https://github.com/SkyBotsDeveloper/Elitegram-Desktop/releases/"_q;
}

[[nodiscard]] bool TrustedRedirect(const QUrl &url) {
	return url.scheme() == u"https"_q
		&& url.userInfo().isEmpty()
		&& url.port(443) == 443
		&& (url.host() == u"release-assets.githubusercontent.com"_q
			|| (url.host() == u"github.com"_q && url.path().startsWith(
				u"/SkyBotsDeveloper/Elitegram-Desktop/releases/download/"_q)));
}

class Checker final : public QObject {
public:
	explicit Checker(QObject *parent) : QObject(parent) {
		_timer.setInterval(kPollMilliseconds);
		connect(&_timer, &QTimer::timeout, this, [=] { check(); });
	}

	void watch() {
		if (Automatic() && _key.size() == 32) {
			_timer.start();
			check();
		} else {
			_timer.stop();
		}
	}

	void check() {
		if (_busy || _staged) return;
		_release.reset();
		_downloadAvailable = false;
		if (_key.size() != 32) {
			_status = u"Signed Elitegram releases are unavailable. Automatic installation is disabled."_q;
			return;
		}
		_status = u"Checking for Elitegram updates…"_q;
		const auto body = std::make_shared<QByteArray>();
		fetch(
			QUrl(Repository() + u"latest/download/elitegram-win64-update.json"_q),
			kFeedLimit,
			[=](QByteArray data) { body->append(data); return true; },
			[=](bool ok) {
				if (!ok) {
					_status = u"Could not read the signed Elitegram release feed."_q;
					return;
				}
				_release = VerifyEnvelope(
					*body,
					_key,
					QString::fromLatin1(ElitegramVersionStr),
					QDateTime::currentSecsSinceEpoch());
				_envelope = _release ? *body : QByteArray();
				_downloadAvailable = _release.has_value();
				_status = _release
					? u"Elitegram %1 is available\n%2"_q.arg(_release->version, _release->notes)
					: u"No newer verified Elitegram release was found."_q;
			});
	}

	void download() {
		if (_busy || !_release) return;
		const auto release = *_release;
		_downloadAvailable = false;
		const auto temp = QFileInfo(QDir::tempPath()).canonicalFilePath();
		const auto profilePath = QDir(cWorkingDir()).filePath(u"tdata"_q);
		const auto profile = QFileInfo(profilePath).canonicalFilePath();
		const auto inside = [&](const QString &path) {
			return temp.compare(path, Qt::CaseInsensitive) == 0
				|| temp.startsWith(path + '/', Qt::CaseInsensitive);
		};
		if (temp.isEmpty() || inside(profilePath)
			|| (!profile.isEmpty() && inside(profile))) {
			_status = u"Could not find temporary storage outside the Elitegram profile."_q;
			_downloadAvailable = true;
			return;
		}
		const auto directory = std::make_shared<QTemporaryDir>(
			QDir(temp).filePath(u"elitegram-update-XXXXXX"_q));
		const auto package = std::make_shared<QSaveFile>(
			directory->filePath(u"candidate.exe"_q));
		if (!directory->isValid() || !package->open(QIODevice::WriteOnly)) {
			_status = u"Could not create temporary update storage."_q;
			_downloadAvailable = true;
			return;
		}
		const auto hash = std::make_shared<QCryptographicHash>(
			QCryptographicHash::Sha256);
		const auto received = std::make_shared<qint64>(0);
		_status = u"Downloading the verified release…"_q;
		fetch(
			QUrl(Repository() + u"download/v%1/Elitegram-Desktop-v%1-Windows-x64.exe"_q
				.arg(release.version)),
			release.size,
			[=](QByteArray data) {
				*received += data.size();
				hash->addData(data);
				_status = u"Downloading Elitegram %1%"_q.arg(*received * 100 / release.size);
				return package->write(data) == data.size();
			},
			[=](bool ok) {
				if (!ok || !MatchesPackage(release, hash->result(), *received)
					|| !package->commit()) {
					_status = u"The download failed package verification. Try again."_q;
					_downloadAvailable = true;
					return;
				}
				auto feed = QSaveFile(directory->filePath(u"release.json"_q));
				if (!feed.open(QIODevice::WriteOnly)
					|| feed.write(_envelope) != _envelope.size() || !feed.commit()) {
					_status = u"Could not stage the verified update. Try again."_q;
					_downloadAvailable = true;
					return;
				}
				_staged = directory;
				_restartAvailable = true;
				_status = u"Package verified. Restart Elitegram to install it."_q;
			});
	}

	void restart() {
#if defined Q_OS_WIN && defined _M_X64
		if (_restartRequested || !_staged || _key.size() != 32) {
			return;
		}
		const auto app = QCoreApplication::arguments();
		const auto executable = QCoreApplication::applicationFilePath();
		const auto helper = QDir(QFileInfo(executable).absolutePath()).filePath(
			u"ElitegramUpdate.exe"_q);
		if (!SafeInstallPath(executable) || !QFileInfo(helper).isFile()
			|| QFileInfo(helper).isSymLink()
			|| !QProcess::startDetached(helper, QStringList{
				u"apply"_q,
				QString::number(QCoreApplication::applicationPid()),
				QDir::currentPath(),
				_staged->path(),
			} + app.mid(1), QFileInfo(helper).absolutePath())) {
			_status = u"Could not start the Elitegram update installer."_q;
			return;
		}
		_staged->setAutoRemove(false);
		_restartRequested = true;
		_restartAvailable = false;
		_status = u"Close Elitegram to finish the update."_q;
		QTimer::singleShot(185000, this, [=] {
			_restartRequested = false;
			_restartAvailable = true;
			_status = u"Elitegram is still open. Choose Restart & Update to try again."_q;
		});
		Core::Quit();
#endif
	}

	rpl::variable<QString> _status = u"Ready to check for Elitegram updates."_q;
	rpl::variable<bool> _downloadAvailable = false;
	rpl::variable<bool> _restartAvailable = false;

private:
	void fetch(
			const QUrl &url,
			qint64 limit,
			Fn<bool(QByteArray)> consume,
			Fn<void(bool)> done) {
		_busy = true;
		auto request = QNetworkRequest(url);
		request.setAttribute(
			QNetworkRequest::RedirectPolicyAttribute,
			QNetworkRequest::UserVerifiedRedirectPolicy);
		request.setMaximumRedirectsAllowed(3);
		request.setTransferTimeout(15000);
		const auto reply = _network.get(request);
		reply->setReadBufferSize(64 * 1024);
		connect(reply, &QNetworkReply::redirected, this, [=](const QUrl &url) {
			if (TrustedRedirect(url)) {
				reply->redirectAllowed();
			} else {
				reply->abort();
			}
		});
		const auto remaining = std::make_shared<qint64>(limit);
		const auto read = [=] {
			const auto data = reply->readAll();
			if (data.isEmpty()) return;
			*remaining -= data.size();
			if (*remaining < 0 || !consume(data)) {
				*remaining = -1;
				if (reply->isRunning()) reply->abort();
			}
		};
		connect(reply, &QNetworkReply::readyRead, this, read);
		connect(reply, &QNetworkReply::finished, this, [=] {
			read();
			_busy = false;
			done(*remaining >= 0 && reply->error() == QNetworkReply::NoError
				&& reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200);
			reply->deleteLater();
		});
	}

	const QByteArray _key = TrustedReleaseKey();
	QTimer _timer;
	QNetworkAccessManager _network;
	std::optional<Release> _release;
	QByteArray _envelope;
	std::shared_ptr<QTemporaryDir> _staged;
	bool _busy = false;
	bool _restartRequested = false;
};

[[nodiscard]] Checker &Instance() {
	static const auto checker = new Checker(QCoreApplication::instance());
	return *checker;
}

} // namespace

bool Automatic() {
	return Core::App().settings().readPref<bool>(kAutomatic, false);
}

void SetAutomatic(bool enabled) {
	Core::App().settings().writePref<bool>(kAutomatic, enabled);
	Core::App().saveSettingsDelayed();
	Instance().watch();
}

void StartWatching() { Instance().watch(); }
void Check() { Instance().check(); }
void Download() { Instance().download(); }
void Restart() { Instance().restart(); }
rpl::producer<QString> Status() { return Instance()._status.value(); }
rpl::producer<bool> CanDownload() { return Instance()._downloadAvailable.value(); }
rpl::producer<bool> CanRestart() { return Instance()._restartAvailable.value(); }

#if defined Q_OS_WIN && defined _M_X64
std::optional<int> HandleUpdateStartup(
		const QStringList &arguments,
		const QString &executable) {
	if (arguments.size() == 3 && arguments[1] == u"-elitegram-update-probe"_q) {
		return (arguments[2] == QString::fromLatin1(ElitegramVersionStr)) ? 0 : 1;
	}
	if (TrustedReleaseKey().size() != 32
		|| !QFileInfo::exists(PendingPath(executable))) {
		return std::nullopt;
	}
	const auto directory = QDir(QFileInfo(executable).absolutePath());
	const auto helper = QFileInfo(directory.filePath(u"ElitegramUpdate.exe"_q));
	if (!SafeInstallPath(executable) || !helper.isFile() || helper.isSymLink()) {
		return 1;
	}
	return QProcess::startDetached(helper.absoluteFilePath(), QStringList{
		u"recover"_q,
		QString::number(GetCurrentProcessId()),
		QDir::currentPath(),
	} + arguments.mid(1), directory.absolutePath()) ? 0 : 1;
}
#endif

} // namespace Elitegram::Updates
