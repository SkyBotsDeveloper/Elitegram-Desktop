#include "elitegram/elitegram_update_manifest.h"

#include "core/update_verify.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QVersionNumber>

namespace Elitegram::Updates {

QByteArray TrustedReleaseKey() {
#ifdef ELITEGRAM_DESKTOP_UPDATE_PUBLIC_KEY
	return QByteArray::fromHex(ELITEGRAM_DESKTOP_UPDATE_PUBLIC_KEY);
#else
	return {};
#endif
}

std::optional<Release> VerifyEnvelope(
		const QByteArray &envelope,
		const QByteArray &trustedEd25519Key,
		const QString &installedVersion,
		qint64 now) {
	if (envelope.size() > 96 * 1024 || trustedEd25519Key.size() != 32) {
		return std::nullopt;
	}
	const auto object = QJsonDocument::fromJson(envelope).object();
	const auto decode = [&](const QString &key) {
		return QByteArray::fromBase64(
			object.value(key).toString().toLatin1(),
			QByteArray::AbortOnBase64DecodingErrors);
	};
	return VerifyRelease(
		decode(QStringLiteral("manifest")),
		decode(QStringLiteral("signature")),
		trustedEd25519Key,
		installedVersion,
		now);
}

std::optional<Release> VerifyRelease(
		const QByteArray &json,
		const QByteArray &signature,
		const QByteArray &trustedEd25519Key,
		const QString &installedVersion,
		qint64 now) {
	constexpr auto kMaxManifestSize = 64 * 1024;
	if (json.isEmpty() || json.size() > kMaxManifestSize
		|| signature.size() != 64 || trustedEd25519Key.size() != 32
		|| !Core::Updates::VerifySignature(
			Core::Updates::ManifestKey{
				.ed25519 = true,
				.x = trustedEd25519Key,
			},
			json,
			signature)) {
		return std::nullopt;
	}

	const auto metadata = QJsonDocument::fromJson(json).object();
	const auto version = metadata.value(QStringLiteral("version")).toString();
	const auto parsed = QVersionNumber::fromString(version);
	const auto previousVersion = metadata.value(QStringLiteral("from")).toString();
	const auto previous = QVersionNumber::fromString(previousVersion);
	const auto size = metadata.value(QStringLiteral("size")).toInteger();
	const auto expiry = metadata.value(QStringLiteral("expires")).toInteger();
	const auto issued = metadata.value(QStringLiteral("issued")).toInteger();
	const auto sha256 = metadata.value(QStringLiteral("sha256")).toString();
	const auto previousSha256 = metadata.value(QStringLiteral("previous_sha256")).toString();
	const auto notes = metadata.value(QStringLiteral("notes")).toString();
	static const auto hashPattern = QRegularExpression(
		QStringLiteral("^[0-9a-f]{64}$"));
	if (metadata.value(QStringLiteral("format")).toInteger() != 2
		|| metadata.value(QStringLiteral("project")).toString()
			!= QStringLiteral("SkyBotsDeveloper/Elitegram-Desktop")
		|| metadata.value(QStringLiteral("channel")).toString()
			!= QStringLiteral("stable")
		|| metadata.value(QStringLiteral("target")).toString()
			!= QStringLiteral("windows-x64")
		|| parsed.segmentCount() != 3 || parsed.toString() != version
		|| previous.segmentCount() != 3 || previous.toString() != previousVersion
		|| parsed <= previous
		|| (!installedVersion.isEmpty() && previousVersion != installedVersion)
		|| issued <= 0 || expiry <= issued
		|| (now > 0 && (issued > now || expiry <= now))
		|| size <= 0 || size > Core::Updates::kMaxPayloadSize
		|| sha256.size() != 64 || !hashPattern.match(sha256).hasMatch()
		|| previousSha256.size() != 64 || !hashPattern.match(previousSha256).hasMatch()
		|| previousSha256 == sha256) {
		return std::nullopt;
	}

	return Release{
		.version = version,
		.previousVersion = previousVersion,
		.notes = notes,
		.sha256 = QByteArray::fromHex(sha256.toLatin1()),
		.previousSha256 = QByteArray::fromHex(previousSha256.toLatin1()),
		.size = size,
	};
}

bool MatchesPackage(const Release &release, const QByteArray &digest, qint64 size) {
	return (size == release.size) && (digest == release.sha256);
}

} // namespace Elitegram::Updates
