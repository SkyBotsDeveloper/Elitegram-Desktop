#pragma once

#include <QtCore/QString>
#include <rpl/rpl.h>

namespace Elitegram::Updates {

void StartWatching();
[[nodiscard]] bool Automatic();
void SetAutomatic(bool enabled);
void Check();
void Download();
[[nodiscard]] rpl::producer<QString> Status();
[[nodiscard]] rpl::producer<bool> CanDownload();

} // namespace Elitegram::Updates
