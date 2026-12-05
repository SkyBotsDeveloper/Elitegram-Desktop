#include "elitegram/elitegram_updates.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "core/version.h"
#include "elitegram/elitegram_update_manifest.h"
#include "settings.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>

#include <memory>

namespace Elitegram::Updates {
namespace {

constexpr auto kAutomatic = "elitegram.desktop.auto_update_check";
constexpr auto kReleasePublicKeyHex = "";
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
		if (_busy) return;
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
				const auto document = QJsonDocument::fromJson(*body).object();
				_release = VerifyRelease(
					QByteArray::fromBase64(document.value(u"manifest"_q).toString().toLatin1(),
						QByteArray::AbortOnBase64DecodingErrors),
					QByteArray::fromBase64(document.value(u"signature"_q).toString().toLatin1(),
						QByteArray::AbortOnBase64DecodingErrors),
					_key,
					QString::fromLatin1(ElitegramVersionStr),
					QDateTime::currentSecsSinceEpoch());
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
			directory->filePath(u"candidate.zip"_q));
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
			QUrl(Repository() + u"download/v%1/Elitegram-Desktop-v%1-Windows-x64.zip"_q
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
				_staged = directory;
				_status = u"Package verified. Restart and installation are disabled in this build."_q;
			});
	}

	rpl::variable<QString> _status = u"Ready to check for Elitegram updates."_q;
	rpl::variable<bool> _downloadAvailable = false;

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

	const QByteArray _key = QByteArray::fromHex(kReleasePublicKeyHex);
	QTimer _timer;
	QNetworkAccessManager _network;
	std::optional<Release> _release;
	std::shared_ptr<QTemporaryDir> _staged;
	bool _busy = false;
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
rpl::producer<QString> Status() { return Instance()._status.value(); }
rpl::producer<bool> CanDownload() { return Instance()._downloadAvailable.value(); }

} // namespace Elitegram::Updates
