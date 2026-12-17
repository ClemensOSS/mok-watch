#include "DesktopAppearance.hpp"
#include <QGuiApplication>

int main(int argc, char** argv)
{
	QGuiApplication app(argc, argv);
	DesktopAppearance desktop;
	int changes = 0;
	QObject::connect(&desktop, &DesktopAppearance::changed, [&] { ++changes; });
	for (uint value : {1u, 2u, 1u})
	{
		if (!QMetaObject::invokeMethod(&desktop, "settingChanged", Qt::DirectConnection,
			Q_ARG(QString, "org.freedesktop.appearance"), Q_ARG(QString, "color-scheme"),
			Q_ARG(QDBusVariant, QDBusVariant(value))))
			return 1;
		if (desktop.resolve("System") != (value == 1 ? "Dark" : "Light") ||
			desktop.resolve("Dark") != "Dark" || desktop.resolve("Light") != "Light")
			return 1;
	}
	return changes == 3 ? 0 : 1;
}
