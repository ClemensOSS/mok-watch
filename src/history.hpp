#pragma once

#include "core.hpp"
#include <QtSql>

class History
{
	QSqlDatabase _database;
	QString _hardware;

public:
	~History();
	History(const QString& path, bool writable, bool initialize = false);
	QSqlQuery query(const QString& sql, const QVariantList& arguments = {});
	void record(const QString& event, const Key& key = {});
	void observe(const Key& key, bool present);
	int attempts();
	void setAttempts(int count);
};
