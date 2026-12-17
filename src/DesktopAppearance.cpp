#include "DesktopAppearance.hpp"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QStyleHints>

static const QString service = "org.freedesktop.portal.Desktop";
static const QString path = "/org/freedesktop/portal/desktop";
static const QString settingsInterface = "org.freedesktop.portal.Settings";
static const QString appearanceGroup = "org.freedesktop.appearance";
static const QString colorKey = "color-scheme";

DesktopAppearance::DesktopAppearance()
{
	connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &DesktopAppearance::changed);
	auto bus = QDBusConnection::sessionBus();
	if (!bus.isConnected())
		return;
	bus.connect(service, path, settingsInterface, "SettingChanged", this,
		SLOT(settingChanged(QString,QString,QDBusVariant)));
	auto request = QDBusMessage::createMethodCall(service, path, settingsInterface, "ReadOne");
	request << appearanceGroup << colorKey;
	auto watcher = new QDBusPendingCallWatcher(bus.asyncCall(request), this);
	connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher]
	{
		QDBusPendingReply<QDBusVariant> reply = *watcher;
		watcher->deleteLater();
		if (reply.isValid())
			settingChanged(appearanceGroup, colorKey, reply.value());
	});
}

void DesktopAppearance::settingChanged(const QString& group, const QString& key, const QDBusVariant& value)
{
	if (group != appearanceGroup || key != colorKey)
		return;
	switch (value.variant().toUInt())
	{
		case 1:
			_preference = Qt::ColorScheme::Dark;
			break;
		case 2:
			_preference = Qt::ColorScheme::Light;
			break;
		default:
			_preference = Qt::ColorScheme::Unknown;
	}
	emit changed();
}

QString DesktopAppearance::resolve(const QString& selection) const
{
	if (selection != "System")
		return selection;
	auto scheme = _preference == Qt::ColorScheme::Unknown ? QGuiApplication::styleHints()->colorScheme() : _preference;
	if (scheme == Qt::ColorScheme::Dark)
		return "Dark";
	if (scheme == Qt::ColorScheme::Light)
		return "Light";
	return "System";
}
