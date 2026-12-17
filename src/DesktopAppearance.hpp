#pragma once

#include <QObject>
#include <QDBusVariant>

class DesktopAppearance : public QObject
{
	Q_OBJECT

	Qt::ColorScheme _preference = Qt::ColorScheme::Unknown;

private slots:
	void settingChanged(const QString& group, const QString& key, const QDBusVariant& value);

public:
	DesktopAppearance();
	QString resolve(const QString& selection) const;

signals:
	void changed();
};
