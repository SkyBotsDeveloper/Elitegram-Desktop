#include "window/window_main_menu_accounts.h"

#include "ui/ui_utility.h"
#include "ui/wrap/vertical_layout.h"

#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QScrollBar>

namespace Window {

MainMenuAccountsScroll::MainMenuAccountsScroll(
	QWidget *parent,
	const style::ScrollArea &st,
	int rowHeight)
: ScrollArea(parent, st)
, _rowHeight(rowHeight) {
	innerResizes() | rpl::on_next([=] {
		updateHeight();
	}, lifetime());

	setCustomWheelProcess([=](not_null<QWheelEvent*> event) {
		const auto delta = Ui::ScrollDeltaF(event);
		if (!scrollTopMax() || std::abs(delta.y()) <= std::abs(delta.x())) {
			return false;
		}
		QCoreApplication::sendEvent(verticalScrollBar(), event.get());
		event->accept();
		return true;
	});

	connect(qApp, &QApplication::focusChanged, this, [=](
			QWidget *,
			QWidget *focused) {
		if (focused && isAncestorOf(focused)) {
			scrollToWidget(focused);
		}
	});
}

void MainMenuAccountsScroll::setAvailableHeight(int height) {
	_availableHeight = height;
	updateHeight();
}

int MainMenuAccountsScroll::resizeGetHeight(int newWidth) {
	if (const auto rows = static_cast<Ui::VerticalLayout*>(widget())) {
		rows->resizeToWidth(newWidth);
	}
	return viewportHeight();
}

int MainMenuAccountsScroll::viewportHeight() const {
	constexpr auto kMaxVisibleRows = 7;
	const auto visibleRows = std::clamp(
		_availableHeight / _rowHeight,
		1,
		kMaxVisibleRows);
	return widget() ? std::min(widget()->height(), visibleRows * _rowHeight) : 0;
}

void MainMenuAccountsScroll::updateHeight() {
	if (const auto height = viewportHeight(); height != this->height()) {
		resize(width(), height);
	}
}

} // namespace Window
