#pragma once

#include "rpl/combine_previous.h"
#include "ui/widgets/scroll_area.h"

namespace Window {

class MainMenuAccountsScroll final : public Ui::RpWidget {
public:
	MainMenuAccountsScroll(
		QWidget *parent,
		const style::ScrollArea &st,
		int rowHeight);

	void setAvailableHeight(int height);
	[[nodiscard]] not_null<Ui::ScrollArea*> scroll();

private:
	int resizeGetHeight(int newWidth) override;
	void resizeEvent(QResizeEvent *e) override;
	[[nodiscard]] int viewportHeight() const;
	void updateHeight();

	const int _rowHeight;
	int _availableHeight = 0;
	Ui::ScrollArea _scroll;
};

} // namespace Window
