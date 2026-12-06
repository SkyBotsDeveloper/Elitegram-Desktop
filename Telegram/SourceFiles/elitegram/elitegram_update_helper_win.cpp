#include "elitegram/elitegram_update_install_win.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>

#include <windows.h>

namespace {

bool NonElevated() {
	auto token = HANDLE();
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
		return false;
	}
	auto elevation = TOKEN_ELEVATION();
	auto length = DWORD();
	const auto success = GetTokenInformation(
		token, TokenElevation, &elevation, sizeof(elevation), &length);
	CloseHandle(token);
	return success && !elevation.TokenIsElevated;
}

bool WaitForParent(const QString &pidText, const QString &executable) {
	auto valid = false;
	const auto pid = pidText.toUInt(&valid);
	if (!valid || !pid) {
		return false;
	}
	const auto process = OpenProcess(
		SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (!process) {
		return GetLastError() == ERROR_INVALID_PARAMETER;
	}
	auto path = std::wstring(32768, L'\0');
	auto size = DWORD(path.size());
	const auto same = QueryFullProcessImageNameW(process, 0, path.data(), &size)
		&& QDir::fromNativeSeparators(QString::fromWCharArray(path.data(), size))
			.compare(executable, Qt::CaseInsensitive) == 0;
	const auto done = same && (WaitForSingleObject(process, 180000) == WAIT_OBJECT_0);
	CloseHandle(process);
	return done;
}

QByteArray ReadBounded(const QString &path, qint64 limit) {
	const auto info = QFileInfo(path);
	auto file = QFile(path);
	if (!info.isFile() || info.isSymLink() || info.size() <= 0
		|| info.size() > limit || !file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const auto data = file.read(limit + 1);
	return (file.error() == QFileDevice::NoError && data.size() <= limit
		&& file.atEnd()) ? data : QByteArray();
}

bool Probe(const QString &executable, const QString &version) {
	auto process = QProcess();
	process.setWorkingDirectory(QFileInfo(executable).absolutePath());
	process.start(executable, { QStringLiteral("-elitegram-update-probe"), version });
	if (!process.waitForFinished(20000)) {
		process.kill();
		process.waitForFinished(5000);
		return false;
	}
	return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

} // namespace

int main(int argc, char *argv[]) {
	auto application = QCoreApplication(argc, argv);
	using namespace Elitegram::Updates;
	const auto key = TrustedReleaseKey();
	const auto arguments = QCoreApplication::arguments();
	const auto apply = arguments.value(1) == QStringLiteral("apply");
	const auto recover = arguments.value(1) == QStringLiteral("recover");
	const auto install = QDir(QCoreApplication::applicationDirPath());
	const auto executable = install.filePath(QStringLiteral("Elitegram.exe"));
	if (key.size() != 32 || !NonElevated() || (!apply && !recover)
		|| arguments.size() < (apply ? 5 : 4) || !SafeInstallPath(executable)
		|| !WaitForParent(arguments[2], executable)) {
		return 1;
	}

	auto restart = false;
	auto exitCode = 1;
	if (apply) {
		const auto path = QFileInfo(arguments[4]);
		const auto temporary = QFileInfo(QDir::tempPath()).canonicalFilePath();
		if (temporary.isEmpty() || !path.isDir()
			|| !path.fileName().startsWith(QStringLiteral("elitegram-update-"))
			|| path.canonicalFilePath().compare(
				QDir(temporary).filePath(path.fileName()), Qt::CaseInsensitive) != 0) {
			return 1;
		}
		const auto directory = QDir(path.canonicalFilePath());
		const auto manifest = directory.filePath(QStringLiteral("release.json"));
		const auto candidate = directory.filePath(QStringLiteral("candidate.exe"));
		const auto result = InstallImage(
			executable,
			ReadBounded(manifest, 96 * 1024),
			ReadBounded(candidate, 256 * 1024 * 1024),
			key,
			QDateTime::currentSecsSinceEpoch(),
			[&](const QString &version) { return Probe(executable, version); });
		if (result == InstallResult::Installed || result == InstallResult::Restored) {
			QFile::remove(manifest);
			QFile::remove(candidate);
			QDir().rmdir(directory.absolutePath());
		}
		restart = result != InstallResult::RecoveryRequired
			&& !QFileInfo::exists(PendingPath(executable));
		exitCode = (result == InstallResult::Installed) ? 0 : 1;
	} else {
		restart = RecoverInstall(executable, key);
		exitCode = restart ? 0 : 1;
	}
	if (restart && !QProcess::startDetached(
			executable, arguments.mid(apply ? 5 : 4), arguments[3])) {
		return 1;
	}
	return exitCode;
}
