#pragma once

#include "elitegram/elitegram_update_manifest.h"

#include <QtCore/QStringList>

#include <functional>

namespace Elitegram::Updates {

enum class InstallResult {
	Refused,
	Installed,
	Restored,
	RecoveryRequired,
};

[[nodiscard]] QString PendingPath(const QString &executable);
[[nodiscard]] bool SafeInstallPath(const QString &executable);
[[nodiscard]] bool RecoverInstall(
	const QString &executable,
	const QByteArray &trustedKey);
[[nodiscard]] InstallResult InstallImage(
	const QString &executable,
	const QByteArray &envelope,
	const QByteArray &image,
	const QByteArray &trustedKey,
	qint64 now,
	const std::function<bool(const QString &)> &probe);

[[nodiscard]] std::optional<int> HandleUpdateStartup(
	const QStringList &arguments,
	const QString &executable);

} // namespace Elitegram::Updates
