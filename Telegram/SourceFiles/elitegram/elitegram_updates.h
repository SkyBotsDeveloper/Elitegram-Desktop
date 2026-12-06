#pragma once

#include <QtCore/QString>
#include <rpl/rpl.h>

namespace Elitegram::Updates {

void StartWatching();
[[nodiscard]] bool Automatic();
void SetAutomatic(bool enabled);
void Check();
void Download();
void Restart();
[[nodiscard]] rpl::producer<QString> Status();
[[nodiscard]] rpl::producer<bool> CanDownload();
[[nodiscard]] rpl::producer<bool> CanRestart();

} // namespace Elitegram::Updates
