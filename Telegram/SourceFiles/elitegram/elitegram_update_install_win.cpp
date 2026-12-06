#include "elitegram/elitegram_update_install_win.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QLockFile>
#include <QtCore/QSaveFile>
#include <QtCore/QtEndian>

#include <windows.h>

#include <cstring>

namespace Elitegram::Updates {
namespace {

constexpr auto kMaxImage = 256 * 1024 * 1024;
constexpr auto kMaxEnvelope = 96 * 1024;

QString BackupPath(const QString &executable) {
	return executable + QStringLiteral(".elitegram-previous");
}

bool PlainFileOrAbsent(const QString &path) {
	const auto native = QDir::toNativeSeparators(path).toStdWString();
	const auto attrs = GetFileAttributesW(native.c_str());
	return (attrs == INVALID_FILE_ATTRIBUTES)
		? (GetLastError() == ERROR_FILE_NOT_FOUND)
		: !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

QByteArray ReadFile(const QString &path, qint64 limit) {
	auto file = QFile(path);
	if (!PlainFileOrAbsent(path) || !file.open(QIODevice::ReadOnly)
		|| file.size() <= 0 || file.size() > limit) {
		return {};
	}
	const auto data = file.read(limit + 1);
	return (file.error() == QFileDevice::NoError
		&& data.size() <= limit && file.atEnd()) ? data : QByteArray();
}

QByteArray Digest(const QByteArray &data) {
	return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

bool X64Image(const QByteArray &image) {
	if (image.size() < 64 || !image.startsWith("MZ")) {
		return false;
	}
	const auto offset = qFromLittleEndian<quint32>(image.constData() + 0x3c);
	return (offset >= 64 && offset <= image.size() - 26)
		&& (std::memcmp(image.constData() + offset, "PE\0\0", 4) == 0)
		&& (qFromLittleEndian<quint16>(image.constData() + offset + 4)
			== IMAGE_FILE_MACHINE_AMD64)
		&& (qFromLittleEndian<quint16>(image.constData() + offset + 24)
			== IMAGE_NT_OPTIONAL_HDR64_MAGIC);
}

bool WriteFile(const QString &path, const QByteArray &data) {
	auto file = QSaveFile(path);
	return PlainFileOrAbsent(path)
		&& file.open(QIODevice::WriteOnly)
		&& file.write(data) == data.size()
		&& file.commit();
}

bool Finish(const QString &executable) {
	if (!QFile::remove(PendingPath(executable))) {
		return false;
	}
	QFile::remove(BackupPath(executable));
	return true;
}

bool Restore(const QString &executable, const Release &release) {
	const auto current = ReadFile(executable, kMaxImage);
	const auto hash = Digest(current);
	if (hash != release.previousSha256) {
		const auto backup = ReadFile(BackupPath(executable), kMaxImage);
		if ((!current.isEmpty() && hash != release.sha256)
			|| !X64Image(backup)
			|| Digest(backup) != release.previousSha256
			|| !WriteFile(executable, backup)) {
			return false;
		}
	}
	return Finish(executable);
}

} // namespace

QString PendingPath(const QString &executable) {
	return executable + QStringLiteral(".elitegram-pending");
}

bool SafeInstallPath(const QString &executable) {
	const auto info = QFileInfo(executable);
	const auto directory = QFileInfo(info.absolutePath());
	return info.isAbsolute()
		&& info.fileName().compare(QStringLiteral("Elitegram.exe"), Qt::CaseInsensitive) == 0
		&& !directory.canonicalFilePath().isEmpty()
		&& directory.canonicalFilePath().compare(
			QDir::cleanPath(directory.absoluteFilePath()), Qt::CaseInsensitive) == 0
		&& (GetDriveTypeW(QDir::toNativeSeparators(
			directory.absoluteFilePath().left(3)).toStdWString().c_str())
			== DRIVE_FIXED)
		&& PlainFileOrAbsent(executable)
		&& PlainFileOrAbsent(BackupPath(executable))
		&& PlainFileOrAbsent(PendingPath(executable));
}

bool RecoverInstall(const QString &executable, const QByteArray &trustedKey) {
	if (!SafeInstallPath(executable) || trustedKey.size() != 32) {
		return false;
	}
	auto lock = QLockFile(PendingPath(executable) + QStringLiteral(".lock"));
	if (!lock.tryLock(0)) {
		return false;
	}
	const auto envelope = ReadFile(PendingPath(executable), kMaxEnvelope);
	// Recovery restores authenticated old bytes even after the offer expires.
	const auto release = VerifyEnvelope(envelope, trustedKey, {}, 0);
	return release && Restore(executable, *release);
}

InstallResult InstallImage(
		const QString &executable,
		const QByteArray &envelope,
		const QByteArray &image,
		const QByteArray &trustedKey,
		qint64 now,
		const std::function<bool(const QString &)> &probe) {
	const auto release = VerifyEnvelope(envelope, trustedKey, {}, now);
	if (!release || now <= 0 || !X64Image(image)
		|| !MatchesPackage(*release, Digest(image), image.size())
		|| !SafeInstallPath(executable)) {
		return InstallResult::Refused;
	}
	auto lock = QLockFile(PendingPath(executable) + QStringLiteral(".lock"));
	if (!lock.tryLock(0) || QFileInfo::exists(PendingPath(executable))) {
		return InstallResult::Refused;
	}
	const auto current = ReadFile(executable, kMaxImage);
	if (!X64Image(current) || Digest(current) != release->previousSha256
		|| !WriteFile(PendingPath(executable), envelope)) {
		return InstallResult::Refused;
	}
	if (WriteFile(BackupPath(executable), current)
		&& WriteFile(executable, image)
		&& probe(release->version)
		&& Finish(executable)) {
		return InstallResult::Installed;
	}
	return Restore(executable, *release)
		? InstallResult::Restored
		: InstallResult::RecoveryRequired;
}

} // namespace Elitegram::Updates
