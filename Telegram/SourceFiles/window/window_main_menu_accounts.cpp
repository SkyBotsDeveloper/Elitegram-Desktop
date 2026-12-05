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
: RpWidget(parent)
, _rowHeight(rowHeight)
, _scroll(this, st) {
	_scroll.innerResizes() | rpl::on_next([=] {
		updateHeight();
	}, lifetime());

	_scroll.setCustomWheelProcess([=](not_null<QWheelEvent*> event) {
		const auto delta = Ui::ScrollDeltaF(event);
		if (!_scroll.scrollTopMax()
			|| std::abs(delta.y()) <= std::abs(delta.x())) {
			return false;
		}
		QCoreApplication::sendEvent(_scroll.verticalScrollBar(), event.get());
		event->accept();
		return true;
	});

	connect(qApp, &QApplication::focusChanged, this, [=](
			QWidget *,
			QWidget *focused) {
		if (focused && isAncestorOf(focused)) {
			_scroll.scrollToWidget(focused);
		}
	});
}

void MainMenuAccountsScroll::setAvailableHeight(int height) {
	_availableHeight = height;
	updateHeight();
}

not_null<Ui::ScrollArea*> MainMenuAccountsScroll::scroll() {
	return &_scroll;
}

int MainMenuAccountsScroll::resizeGetHeight(int newWidth) {
	if (const auto rows = static_cast<Ui::VerticalLayout*>(_scroll.widget())) {
		rows->resizeToWidth(newWidth);
	}
	return viewportHeight();
}

void MainMenuAccountsScroll::resizeEvent(QResizeEvent *e) {
	_scroll.setGeometry(rect());
}

int MainMenuAccountsScroll::viewportHeight() const {
	constexpr auto kMaxVisibleRows = 7;
	const auto visibleRows = std::clamp(
		_availableHeight / _rowHeight,
		1,
		kMaxVisibleRows);
	const auto rows = _scroll.widget();
	return rows ? std::min(rows->height(), visibleRows * _rowHeight) : 0;
}

void MainMenuAccountsScroll::updateHeight() {
	if (const auto height = viewportHeight(); height != this->height()) {
		resize(width(), height);
	}
}

} // namespace Window
