#pragma once

#include <QtCore>
#include <QSslCertificate>

inline const QString configPath = "/etc/mok-watch/config.json";
inline const QString hashPath = "/etc/mok-watch/password.hash";
inline const QString databasePath = "/var/lib/mok-watch/history.sqlite";

void require(bool ok, const QString& error);
QByteArray readFile(const QString& path);
QByteArray run(const QString& program, const QStringList& arguments, const QByteArray& input = {});
bool secureBoot();

struct Key
{
	QByteArray der;
	QString source;
	bool enabled = true;

	QSslCertificate certificate() const;
	QString name() const;
	QString id() const;
	QString status() const;
};

struct Settings
{
	QList<Key> keys;
	bool monitor = false;
	bool automatic = false;
	bool reboot = false;
	int limit = 1;

	static Settings parse(const QJsonObject& json);
	QJsonObject json() const;
};

QList<QByteArray> signatureList(QByteArray data);
bool pending();
bool enrolled(const Key& key);

struct Decision
{
	QString reason;
	bool queue = false;
	bool restart = false;
};

Decision decide(const Settings& settings, bool manual, bool busy, int attempts, bool missing);
