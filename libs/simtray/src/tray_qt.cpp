#include "simtray/tray.h"

#include <QAction>
#include <QApplication>
#include <QDesktopServices>
#include <QMenu>
#include <QPainter>
#include <QSystemTrayIcon>
#include <QUrl>

#include <atomic>

namespace simtray {

namespace {

QIcon makeBadgeIcon(Color c, char letter) {
    QIcon icon;
    for (int size : {16, 20, 24, 32, 48, 64}) {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(c.r, c.g, c.b));
        const qreal radius = size * 0.22;
        p.drawRoundedRect(QRectF(0.5, 0.5, size - 1, size - 1), radius, radius);

        QFont font = QApplication::font();
        font.setBold(true);
        font.setPixelSize(int(size * 0.68));
        p.setFont(font);
        p.setPen(Qt::white);
        p.drawText(pm.rect(), Qt::AlignCenter, QString(QLatin1Char(letter)));
        icon.addPixmap(pm);
    }
    return icon;
}

} // namespace

struct Tray::Impl {
    // QApplication keeps references to argc/argv for its whole lifetime.
    int argc = 1;
    char arg0[16] = "simcontrol";
    char* argv[2] = {arg0, nullptr};
    std::unique_ptr<QApplication> app;

    QString title;
    char letter = '?';
    std::vector<MenuItem> items;
    QSystemTrayIcon* icon = nullptr;
    std::unique_ptr<QMenu> menu;
    std::atomic<bool> closed{false};

    void activate(std::size_t index) const {
        if (index >= items.size())
            return;
        const auto& item = items[index];
        if (item.label.empty() || !item.onClick || (item.enabled && !item.enabled()))
            return;
        item.onClick();
    }

    // Rebuilt every time the menu opens so `enabled` reflects the current state.
    void rebuildMenu() {
        menu->clear();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            if (item.label.empty()) {
                menu->addSeparator();
                continue;
            }
            QAction* action = menu->addAction(QString::fromStdString(item.label));
            action->setEnabled(!item.enabled || item.enabled());
            QObject::connect(action, &QAction::triggered, menu.get(), [this, i] { activate(i); });
        }
    }
};

Tray::Tray(std::string title, char letter, std::vector<MenuItem> menu) : impl_(std::make_unique<Impl>()) {
    auto& d = *impl_;
    if (!qApp)
        d.app = std::make_unique<QApplication>(d.argc, d.argv);
    QApplication::setQuitOnLastWindowClosed(false);  // there are no windows; only quit() ends run()

    d.title = QString::fromStdString(title);
    d.letter = letter;
    d.items = std::move(menu);

    d.menu = std::make_unique<QMenu>();
    QObject::connect(d.menu.get(), &QMenu::aboutToShow, d.menu.get(), [impl = impl_.get()] { impl->rebuildMenu(); });
    d.rebuildMenu();

    d.icon = new QSystemTrayIcon(makeBadgeIcon(colors::offline, letter), d.menu.get());
    d.icon->setToolTip(d.title);
    d.icon->setContextMenu(d.menu.get());
    QObject::connect(d.icon, &QSystemTrayIcon::activated, d.menu.get(),
                     [impl = impl_.get()](QSystemTrayIcon::ActivationReason reason) {
                         if (reason == QSystemTrayIcon::DoubleClick)
                             impl->activate(0);  // double-click runs the first menu item
                     });
    d.icon->show();
}

Tray::~Tray() {
    impl_->closed = true;
    if (impl_->icon)
        impl_->icon->hide();
    impl_->menu.reset();  // owns the tray icon
    impl_->app.reset();
}

void Tray::post(std::function<void()> fn) {
    if (impl_->closed)
        return;
    QMetaObject::invokeMethod(qApp, [fn = std::move(fn)] { fn(); }, Qt::QueuedConnection);
}

void Tray::setStatus(Color color, const std::string& tooltip) {
    post([impl = impl_.get(), color, tip = QString::fromStdString(tooltip)] {
        if (impl->closed)
            return;
        impl->icon->setIcon(makeBadgeIcon(color, impl->letter));
        impl->icon->setToolTip(tip.isEmpty() ? impl->title : impl->title + QStringLiteral(" — ") + tip);
    });
}

int Tray::run() {
    const int rc = QApplication::exec();
    impl_->closed = true;
    return rc;
}

void Tray::quit() {
    QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
}

void openUrl(const std::string& url) {
    QDesktopServices::openUrl(QUrl(QString::fromStdString(url)));
}

} // namespace simtray
