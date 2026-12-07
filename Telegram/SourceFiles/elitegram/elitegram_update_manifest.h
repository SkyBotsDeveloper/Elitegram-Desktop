#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <optional>

namespace Elitegram::Updates {

inline constexpr auto kMaxImageSize = qint64(320) * 1024 * 1024;

struct Release {
	QString version;
	QString previousVersion;
	QString notes;
	QByteArray sha256;
	QByteArray previousSha256;
	qint64 size = 0;
};

[[nodiscard]] QByteArray TrustedReleaseKey();
[[nodiscard]] std::optional<Release> VerifyEnvelope(
	const QByteArray &envelope,
	const QByteArray &trustedEd25519Key,
	const QString &installedVersion,
	qint64 now);

[[nodiscard]] std::optional<Release> VerifyRelease(
	const QByteArray &json,
	const QByteArray &signature,
	const QByteArray &trustedEd25519Key,
	const QString &installedVersion,
	qint64 now);

[[nodiscard]] bool MatchesPackage(
	const Release &release,
	const QByteArray &digest,
	qint64 size);

} // namespace Elitegram::Updates
