#include "history.hpp"

static QString hardwareValue(const QString& name)
{
	QFile file("/sys/class/dmi/id/" + name);
	return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll().trimmed()) : "unknown";
}

History::History(const QString& path, bool writable, bool initialize)
{
	_database = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
	_database.setDatabaseName(path);
	if (!writable)
		_database.setConnectOptions("QSQLITE_OPEN_READONLY");
	require(initialize || QFileInfo::exists(path), "Recovery state unavailable. Apply settings first.");
	require(_database.open(), _database.lastError().text());
	if (!writable)
		return;
	query("PRAGMA synchronous=FULL");
	if (initialize)
	{
		query("CREATE TABLE IF NOT EXISTS state (id INTEGER PRIMARY KEY, attempts INTEGER NOT NULL)");
		query("INSERT OR IGNORE INTO state VALUES(1,0)");
		query("CREATE TABLE IF NOT EXISTS events (time TEXT, fingerprint TEXT, name TEXT, event TEXT, hardware TEXT)");
		query("CREATE INDEX IF NOT EXISTS keyHistory ON events(fingerprint,event)");
	}
	_hardware = hardwareValue("board_name") + " / BIOS " + hardwareValue("bios_version");
	auto last = query("SELECT hardware FROM events ORDER BY rowid DESC LIMIT 1");
	if (last.next() && last.value(0).toString() != _hardware)
		record("Hardware or BIOS changed");
}

QSqlQuery History::query(const QString& sql, const QVariantList& arguments)
{
	QSqlQuery result(_database);
	require(result.prepare(sql), result.lastError().text());
	for (const auto& value : arguments)
		result.addBindValue(value);
	if (!result.exec())
		throw std::runtime_error(result.lastError().text().toStdString());
	return result;
}

void History::record(const QString& event, const Key& key)
{
	query("INSERT INTO events VALUES(?,?,?,?,?)", {QDateTime::currentDateTimeUtc().toString(Qt::ISODate),
		key.der.isEmpty() ? QString() : key.id(), key.der.isEmpty() ? "System" : key.name(), event, _hardware});
	qInfo().noquote() << event << (key.der.isEmpty() ? QString() : key.id());
}

void History::observe(const Key& key, bool present)
{
	auto last = query("SELECT event FROM events WHERE fingerprint=? AND event IN "
		"('Missing','Enrolled','Enrollment confirmed','Previously enrolled') ORDER BY rowid DESC LIMIT 1", {key.id()});
	bool known = last.next();
	if (!present)
		record("Missing", key);
	else if (!known)
		record("Previously enrolled", key);
	else if (last.value(0) == "Missing")
		record("Enrollment confirmed", key);
	else
		record("Enrolled", key);
}

int History::attempts()
{
	auto result = query("SELECT attempts FROM state WHERE id=1 AND typeof(attempts)='integer'");
	require(result.next() && result.value(0).toLongLong() >= 0 && result.value(0).toLongLong() <= 5, "Invalid recovery counter");
	return result.value(0).toInt();
}

void History::setAttempts(int count)
{
	require(query("UPDATE state SET attempts=? WHERE id=1", {count}).numRowsAffected() == 1, "Cannot persist attempt");
	require(attempts() == count, "Attempt verification failed");
}

History::~History()
{
	auto name = _database.connectionName();
	_database = QSqlDatabase();
	QSqlDatabase::removeDatabase(name);
}
