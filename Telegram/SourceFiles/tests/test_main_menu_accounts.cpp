#include "tests/test_main.h"

#include "base/invoke_queued.h"
#include "styles/palette.h"
#include "ui/click_handler.h"
#include "ui/effects/animations.h"
#include "ui/style/style_core_palette.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/rp_window.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/wrap/vertical_layout_reorder.h"
#include "window/window_main_menu_accounts.h"

#include <QtCore/QDebug>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtGui/QPalette>
#include <QtGui/QtEvents>

namespace Test {
namespace {

void Wait(int ms = 0) {
	auto loop = QEventLoop();
	QTimer::singleShot(ms, &loop, &QEventLoop::quit);
	loop.exec();
}

void Mouse(QWidget *target, QEvent::Type type, QPoint point) {
	auto event = QMouseEvent(
		type,
		QPointF(point),
		QPointF(target->mapToGlobal(point)),
		(type == QEvent::MouseMove) ? Qt::NoButton : Qt::LeftButton,
		(type == QEvent::MouseButtonRelease) ? Qt::NoButton : Qt::LeftButton,
		Qt::NoModifier);
	QApplication::sendEvent(target, &event);
}

bool Wheel(QWidget *target, int delta) {
	const auto center = target->rect().center();
	auto event = QWheelEvent(
		QPointF(center),
		QPointF(target->mapToGlobal(center)),
		QPoint(),
		QPoint(0, delta),
		Qt::NoButton,
		Qt::NoModifier,
		Qt::NoScrollPhase,
		false);
	event.ignore();
	QApplication::sendEvent(target, &event);
	return event.isAccepted();
}

[[nodiscard]] int Run(not_null<Ui::RpWidget*> body) {
	Ui::Animations::Manager::SetScheduleWithInvokeQueued(true);
	QApplication::setActiveWindow(body->window());
	const auto theme = qEnvironmentVariable("ELITEGRAM_ACCOUNT_SCROLL_THEME");
	if (theme == u"dark"_q) {
		auto night = style::palette();
		using Result = style::palette::SetResult;
		const auto color = [&](const char *key, uchar r, uchar g, uchar b, uchar a) {
			return night.setColor(QLatin1String(key), r, g, b, a) == Result::Ok;
		};
		if (!color("windowBg", 0x17, 0x21, 0x2b, 0xff)
			|| !color("windowFg", 0xf5, 0xf5, 0xf5, 0xff)
			|| !color("windowBoldFg", 0xe9, 0xe8, 0xe8, 0xff)
			|| !color("windowBoldFgOver", 0xe9, 0xe9, 0xe9, 0xff)
			|| !color("windowBgOver", 0x23, 0x2e, 0x3c, 0xff)
			|| !color("windowFgOver", 0xe9, 0xec, 0xf0, 0xff)
			|| !color("scrollBarBg", 0xff, 0xff, 0xff, 0x53)
			|| !color("scrollBg", 0xff, 0xff, 0xff, 0x1a)) {
			qCritical() << "Could not apply the sidebar fixture's dark palette.";
			return 1;
		}
		night.finalize();
		style::main_palette::apply(night);
	}
	const auto &buttonStyle = st::defaultSettingsButton;
	const auto rowHeight = buttonStyle.padding.top()
		+ buttonStyle.height
		+ buttonStyle.padding.bottom();
	const auto width = scale(274);
	const auto cover = scale(126);
	const auto menuRows = {
		u"My Profile", u"New Group", u"New Channel", u"Contacts",
		u"Calls", u"Saved Messages", u"Settings", u"Night Mode",
	};
	auto failed = 0;
	const auto check = [&](bool passed, const char *label) {
		if (!passed) {
			++failed;
			qCritical() << "Account sidebar fixture:" << label;
		}
	};
	const auto addButton = [&](Ui::VerticalLayout *parent, QString name) {
		const auto button = parent->add(object_ptr<Ui::SettingsButton>(
			parent,
			rpl::single(std::move(name)),
			buttonStyle));
		button->setFocusPolicy(Qt::TabFocus);
		return button;
	};

	for (const auto count : { 1, 6, 7, 8, 25, 50, 100 }) {
		qInfo() << "Begin synthetic rows:" << count;
		auto frame = object_ptr<Ui::RpWidget>(body);
		auto palette = frame->palette();
		palette.setColor(QPalette::Window, st::windowBg->c);
		frame->setPalette(palette);
		frame->setAutoFillBackground(true);
		auto header = object_ptr<Ui::SettingsButton>(
			frame,
			rpl::single(u"Elitegram | Synthetic accounts"_q),
			buttonStyle);
		header->setGeometry(0, 0, width, cover);
		auto outer = object_ptr<Ui::ScrollArea>(frame, st::defaultSolidScroll);
		const auto layout = outer->setOwnedWidget(
			object_ptr<Ui::VerticalLayout>(outer));
		const auto expanded = layout->add(
			object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
				layout,
				object_ptr<Ui::VerticalLayout>(layout)));
		const auto section = expanded->entity();
		const auto accountViewport = section->add(
			object_ptr<Window::MainMenuAccountsScroll>(
				section,
				st::defaultSolidScroll,
				rowHeight));
		const auto accounts = accountViewport->scroll().get();
		const auto rows = accounts->setOwnedWidget(
			object_ptr<Ui::VerticalLayout>(accounts));

		auto chosen = 0;
		auto buttons = std::vector<Ui::SettingsButton*>();
		for (auto i = 1; i <= count; ++i) {
			const auto button = addButton(
				rows.data(),
				u"Account %1"_q.arg(i));
			button->setClickedCallback([&, i] { chosen = i; });
			buttons.push_back(button);
		}
		const auto add = addButton(section, u"Add Account"_q);
		for (const auto label : menuRows) {
			addButton(layout.data(), QString::fromUtf16(label));
		}
		const auto night = layout->widgetAt(layout->count() - 1);
		const auto footer = layout->add(
			object_ptr<Ui::VerticalLayout>(layout));
		const auto brand = footer->add(
			object_ptr<Ui::FlatLabel>(footer, u"Elitegram Desktop 1.1.1"_q),
			{ scale(25), scale(6), scale(25), scale(1) });
		const auto version = footer->add(
			object_ptr<Ui::FlatLabel>(footer),
			{ scale(25), scale(1), scale(25), scale(10) });
		version->setMarkedText(TextWithEntities{ u"Telegram 7.5.1 \u2013 "_q }
			.append(Ui::Text::Link(u"About"_q, 1)));
		auto aboutClicks = 0;
		const auto aboutHandler = std::make_shared<LambdaClickHandler>([&] {
			++aboutClicks;
		});
		version->setLink(1, aboutHandler);
		layout->resizeToWidth(width);
		const auto fixed = cover + footer->height()
			+ (int(menuRows.size()) + 1) * rowHeight;
		const auto resize = [&](int visibleRows, int extra = 0) {
			const auto height = std::max(
				cover + rowHeight,
				fixed + visibleRows * rowHeight + extra);
			frame->resize(width, height);
			outer->setGeometry(0, cover, width, height - cover);
			accountViewport->setAvailableHeight(height - fixed);
			layout->resizeToWidth(width);
			Wait();
		};
		expanded->toggle(true, anim::type::instant);
		frame->show();
		resize(7);
		check(accounts->height() == std::min(count, 7) * rowHeight,
			"seven-row cap or smaller content");
		check((accounts->scrollTopMax() > 0) == (count > 7),
			"inner range only for overflowing rows");
		check(!outer->scrollTopMax(), "fixed menu fits normal height");
		check(!accounts->isAncestorOf(add), "Add Account outside inner scroll");
		const auto addPosition = add->mapTo(frame, QPoint());
		const auto nightPosition = night->mapTo(frame, QPoint());
		check(nightPosition.y() + night->height() <= frame->height(),
			"Night Mode and earlier menu items visible");
		check(brand->mapTo(frame, QPoint()).y()
				<= nightPosition.y() + night->height() + scale(7)
			&& version->mapTo(frame, QPoint()).y() + version->height()
				<= frame->height(),
			"compact footer immediately follows Night Mode and fits");
		check(version->textMaxWidth() <= version->width(),
			"version and About label fit the footer width");
		const auto about = QPoint(
			version->textMaxWidth() - scale(10),
			version->height() / 2);
		Mouse(version, QEvent::MouseButtonPress, about);
		check(ClickHandler::getPressed() == aboutHandler,
			"native hit test selects the About link");
		Mouse(version, QEvent::MouseButtonRelease, about);
		Wait(100);
		check(aboutClicks == 1, "About link invokes its callback");

		if (count > 7) {
			check(Wheel(accounts->viewport(), -120)
				&& accounts->scrollTop() > 0, "wheel scrolls the nested list");
			check(!outer->scrollTop()
				&& add->mapTo(frame, QPoint()) == addPosition
				&& night->mapTo(frame, QPoint()) == nightPosition,
				"wheel leaves the outer controls fixed");
			accounts->scrollToY(accounts->scrollTopMax());
			check(Wheel(accounts->viewport(), -120),
				"wheel is consumed at the inner boundary");
		}

		accounts->scrollToY(accounts->scrollTopMax());
		const auto last = buttons.back();
		Mouse(last, QEvent::MouseButtonPress, last->rect().center());
		Mouse(last, QEvent::MouseButtonRelease, last->rect().center());
		check(chosen == count, "synthetic selection on last rendered row");

		if (count == 8) {
			accounts->scrollToY(0);
			auto reorder = Ui::VerticalLayoutReorder(rows.data(), accounts);
			auto reordered = false;
			auto lifetime = rpl::lifetime();
			reorder.updates() | rpl::on_next([&](const auto &state) {
				if (state.state == Ui::VerticalLayoutReorder::State::Applied) {
					reordered = state.oldPosition == 0 && state.newPosition > 0;
				}
			}, lifetime);
			reorder.start();
			const auto first = buttons.front();
			const auto start = first->rect().center();
			Mouse(first, QEvent::MouseButtonPress, start);
			Mouse(first, QEvent::MouseMove, start + QPoint(0, 2 * rowHeight));
			Mouse(first, QEvent::MouseButtonRelease, start);
			check(reordered && rows->widgetAt(0) != first,
				"native drag reorders synthetic rows");
		}

		if (count == 25 || count == 100) {
			accounts->scrollToY(0);
			accounts->updateBars();
			auto vertical = static_cast<Ui::ScrollBar*>(nullptr);
			for (const auto child : accounts->children()) {
				const auto bar = dynamic_cast<Ui::ScrollBar*>(child);
				if (bar && bar->isVisible() && bar->height() > bar->width()) {
					vertical = bar;
					break;
				}
			}
			check(vertical != nullptr, "native vertical scrollbar is visible");
			if (vertical) {
				const auto start = QPoint(vertical->width() / 2,
					std::max(2, vertical->height() * 7 / (2 * count)));
				Mouse(vertical, QEvent::MouseButtonPress, start);
				Mouse(vertical, QEvent::MouseMove, start + QPoint(0, scale(70)));
				Mouse(vertical, QEvent::MouseButtonRelease,
					start + QPoint(0, scale(70)));
				check(accounts->scrollTop() > 0, "native scrollbar drag scrolls");
			}

			accounts->scrollToY(0);
			buttons.front()->setFocus(Qt::TabFocusReason);
			last->setFocus(Qt::TabFocusReason);
			Wait();
			check(accounts->scrollTop() == accounts->scrollTopMax(),
				"keyboard focus reveals the last row");

			const auto output = qEnvironmentVariable("ELITEGRAM_ACCOUNT_SCROLL_SCREENSHOTS");
			const auto path = QDir(output).filePath(u"accounts-%1-%2-%3x.png"_q.arg(
				count
			).arg(theme, qEnvironmentVariable("QT_SCALE_FACTOR")));
			check(!output.isEmpty() && frame->grab().save(path),
				"save screenshot with a scrolled list");
		}

		resize(3);
		check(accounts->height() == std::min(count, 3) * rowHeight,
			"short window reduces the inner viewport");
		resize(3, rowHeight / 2);
		check(accounts->height() == std::min(
				count * rowHeight,
				3 * rowHeight + rowHeight / 2)
			&& !outer->scrollTopMax(),
			"intermediate height uses all available space without outer scroll");
		resize(9);
		check(accounts->height() == std::min(count, 7) * rowHeight,
			"tall window retains the seven-row maximum");
		resize(-6);
		check(outer->scrollTopMax() > 0, "outer scroll available as fallback");
		outer->scrollToY(0);
		if (count > 1) {
			accounts->scrollToY(accounts->scrollTopMax());
			check(Wheel(accounts->viewport(), -120) && !outer->scrollTop(),
				"inner boundary does not scroll the short outer menu");
		}
		outer->scrollToWidget(night);
		check(outer->scrollTop() > 0, "outer fallback can reach Night Mode");
		outer->scrollToWidget(version);
		check(version->mapTo(frame, QPoint()).y() + version->height()
				<= frame->height(),
			"outer fallback can reach the full About label");

		expanded->toggle(false, anim::type::normal);
		Wait(340);
		check(expanded->isHidden(), "accounts and Add collapse together");
		expanded->toggle(true, anim::type::normal);
		Wait(340);
		check(expanded->isVisible() && add->isVisible(),
			"accounts and Add expand together");
		qInfo() << "Synthetic rows:" << count << "row height:" << rowHeight;
	}
	qInfo() << "Account sidebar fixture complete. Failures:" << failed;
	return failed ? 1 : 0;
}

} // namespace

QString name() {
	return u"test_main_menu_accounts"_q;
}

void test(not_null<Ui::RpWindow*> window, not_null<Ui::RpWidget*> body) {
	InvokeQueued(body, [=] {
		const auto result = Run(body);
		InvokeQueued(window, [=] {
			QApplication::setQuitOnLastWindowClosed(false);
			window->close();
			QCoreApplication::exit(result);
		});
	});
}

} // namespace Test
