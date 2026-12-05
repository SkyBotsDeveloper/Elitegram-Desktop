#pragma once

#include "ui/widgets/scroll_area.h"

namespace Window {

class MainMenuAccountsScroll final : public Ui::ScrollArea {
public:
	MainMenuAccountsScroll(
		QWidget *parent,
		const style::ScrollArea &st,
		int rowHeight);

	void setAvailableHeight(int height);

private:
	int resizeGetHeight(int newWidth) override;
	[[nodiscard]] int viewportHeight() const;
	void updateHeight();

	const int _rowHeight;
	int _availableHeight = 0;
};

} // namespace Window
