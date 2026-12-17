#include "core.hpp"

void require(bool ok, const QString& error)
{
	if (!ok)
		throw std::runtime_error(error.toStdString());
}

QByteArray readFile(const QString& path)
{
	QFile file(path);
	require(file.open(QIODevice::ReadOnly), "Cannot read " + path);
	auto bytes = file.read(1024 * 1024 + 1);
	require(file.error() == QFile::NoError && bytes.size() <= 1024 * 1024, "Invalid file size or read error for " + path);
	return bytes;
}

QByteArray run(const QString& program, const QStringList& arguments, const QByteArray& input)
{
	QProcess process;
	auto environment = QProcessEnvironment::systemEnvironment();
	environment.insert("LC_ALL", "C.UTF-8");
	process.setProcessEnvironment(environment);
	process.start(program, arguments);
	require(process.waitForStarted(), "Cannot start " + program);
	process.write(input);
	process.closeWriteChannel();
	require(process.waitForFinished(30000), program + " timed out");
	if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
	{
		auto detail = QString::fromUtf8(process.readAllStandardError()).trimmed();
		if (program == "/usr/bin/pkexec" && !detail.isEmpty())
			throw std::runtime_error(detail.toStdString());
		throw std::runtime_error((program + " failed. " + detail).toStdString());
	}
	return process.readAllStandardOutput().trimmed();
}

bool secureBoot()
{
	const auto result = run("/usr/bin/mokutil", {"--sb-state"});
	require(result == "SecureBoot enabled" || result.startsWith("SecureBoot disabled"), "Unexpected Secure Boot state");
	return result == "SecureBoot enabled";
}

QSslCertificate Key::certificate() const
{
	QSslCertificate cert(der, QSsl::Der);
	require(!cert.isNull() && cert.toDer() == der, "Expected one X.509 certificate");
	return cert;
}

QString Key::name() const
{
	return certificate().subjectDisplayName();
}

QString Key::id() const
{
	return QCryptographicHash::hash(der, QCryptographicHash::Sha256).toHex();
}

Settings Settings::parse(const QJsonObject& json)
{
	Settings result;
	for (const auto* field : {"monitor", "automatic", "reboot"})
		require(json.value(field).isBool(), "Invalid recovery settings");
	result.monitor = json["monitor"].toBool();
	result.automatic = json["automatic"].toBool();
	result.reboot = json["reboot"].toBool();
	result.limit = json["limit"].toInt();
	require(result.limit >= 1 && result.limit <= 5, "Select 1 to 5 attempts");
	require(json["keys"].isArray() && json["keys"].toArray().size() <= 32, "Expected up to 32 certificates");
	QSet<QString> ids;
	for (const auto item : json["keys"].toArray())
	{
		auto object = item.toObject();
		Key key{QByteArray::fromBase64(object["der"].toString().toLatin1()), object["source"].toString(), object["enabled"].toBool()};
		require(object["enabled"].isBool() && key.source.size() <= 1024 && key.der.size() <= 16384, "Invalid certificate entry");
		key.certificate();
		require(key.id() == object["sha256"].toString() && !ids.contains(key.id()), "Duplicate or changed certificate");
		ids.insert(key.id());
		result.keys.append(key);
	}
	return result;
}

QJsonObject Settings::json() const
{
	QJsonArray array;
	for (const auto& key : keys)
		array.append(QJsonObject{{"der", QString::fromLatin1(key.der.toBase64())}, {"source", key.source},
			{"enabled", key.enabled}, {"sha256", key.id()}});
	return {{"monitor", monitor}, {"automatic", automatic}, {"reboot", reboot}, {"limit", limit}, {"keys", array}};
}

// efivarfs prefixes each EFI_SIGNATURE_LIST sequence with four attribute bytes.
QList<QByteArray> signatureList(QByteArray data)
{
	require(data.size() >= 4, "Missing EFI variable attributes");
	data.remove(0, 4);
	QList<QByteArray> certificates;
	while (!data.isEmpty())
	{
		require(data.size() >= 28, "Truncated EFI signature list");
		auto size = qFromLittleEndian<quint32>(data.constData() + 16);
		auto header = qFromLittleEndian<quint32>(data.constData() + 20);
		auto stride = qFromLittleEndian<quint32>(data.constData() + 24);
		require(size >= 28 && size <= data.size() && header <= size - 28 && stride > 16 &&
			(size - 28 - header) % stride == 0, "Invalid EFI signature list");
		require(data.startsWith(QByteArray::fromHex("a159c0a5e494a74a87b5ab155c2bf072")), "Unexpected EFI signature type");
		for (quint32 offset = 28 + header; offset < size; offset += stride)
			certificates.append(data.mid(offset + 16, stride - 16));
		data.remove(0, size);
	}
	return certificates;
}

bool pending()
{
	return !run("/usr/bin/mokutil", {"--list-new"}).isEmpty() || !run("/usr/bin/mokutil", {"--list-delete"}).isEmpty();
}

QString Key::status() const
{
	if (!enabled)
		return "Disabled";
	QTemporaryFile file;
	require(file.open() && file.write(der) == der.size() && file.flush(), "Cannot stage certificate");
	QProcess process;
	process.start("/usr/bin/mokutil", {"--ignore-keyring", "--test-key", file.fileName()});
	require(process.waitForFinished(10000) && process.exitStatus() == QProcess::NormalExit, "MOK check failed");
	const auto output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
	require(process.readAllStandardError().isEmpty(), "MOK check reported an error");
	if (process.exitCode() == 1 && output == file.fileName() + " is already enrolled")
		return "Enrolled";
	if (output == file.fileName() + " is already in the enrollment request")
		return "Pending";
	require(process.exitCode() == 0 && output == file.fileName() + " is not enrolled", "Unrecognized MOK status. " + output);
	return "Missing";
}

Decision decide(const Settings& settings, bool manual, bool busy, int attempts, bool missing)
{
	if (!missing)
		return {"All selected certificates enrolled"};
	if (busy)
		return {"Another MOK request is pending"};
	if (!manual && !(settings.monitor && settings.automatic))
		return {"Automatic enrollment disabled"};
	if (!manual && attempts >= settings.limit)
		return {"Attempt limit reached"};
	return {"Ready to request enrollment", true, !manual && settings.reboot};
}
