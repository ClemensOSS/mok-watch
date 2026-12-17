#include <sys/stat.h>
#include "history.hpp"
#include <unistd.h>
#include <sys/file.h>

static void saveFile(const QString& path, const QByteArray& data, bool secret = false)
{
	QSaveFile file(path);
	require(file.open(QIODevice::WriteOnly), "Cannot write " + path);
	if (secret)
		require(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner), "Cannot protect password hash");
	require(file.write(data) == data.size() && file.commit(), "Cannot save " + path);
}

static QJsonObject request()
{
	QFile input;
	require(input.open(stdin, QIODevice::ReadOnly), "Cannot read request");
	auto bytes = input.read(1024 * 1024 + 1);
	require(bytes.size() <= 1024 * 1024, "Request too large");
	return QJsonDocument::fromJson(bytes).object();
}

static QByteArray passwordHash(const QString& password, const QString& salt = {})
{
	require(QRegularExpression("^[a-zA-Z0-9]{8,16}\\z").match(password).hasMatch(), "Use 8 to 16 ASCII letters or digits");
	QStringList arguments{"passwd", "-6", "-stdin"};
	if (!salt.isEmpty())
		arguments << "-salt" << salt;
	auto hash = run("/usr/bin/openssl", arguments, password.toLatin1() + "\n");
	require(hash.startsWith("$6$"), "Hash generation failed");
	return hash;
}

static void verifyPassword()
{
	const auto stored = readFile(hashPath).trimmed();
	const auto match = QRegularExpression(R"(^\$6\$([a-zA-Z0-9./]{1,16})\$[a-zA-Z0-9./]{86}\z)").match(QString::fromLatin1(stored));
	require(match.hasMatch(), "The saved password hash is invalid. Set a new MOK password.");
	const auto candidate = passwordHash(request()["password"].toString(), match.captured(1));
	QTextStream(stdout) << (candidate == stored ? "match" : "mismatch") << Qt::endl;
}

static void configure(History& history, const QJsonObject& data)
{
	auto settings = Settings::parse(data);
	auto password = data["password"].toString();
	bool clear = data["clear"].toBool();
	bool replace = !password.isEmpty();
	require(!settings.automatic || (!clear && (replace || QFileInfo::exists(hashPath))), "Set an enrollment password first");
	if (replace)
		saveFile(hashPath, passwordHash(password), true);
	auto json = settings.json();
	json["passwordSet"] = !clear && QFileInfo::exists(hashPath);
	saveFile(configPath, QJsonDocument(json).toJson(QJsonDocument::Compact));
	if (clear && QFileInfo::exists(hashPath))
		require(QFile::remove(hashPath), "Cannot clear password");
	if (data["reset"].toBool())
	{
		history.setAttempts(0);
		history.record("Attempts reset by administrator");
	}
	run("/usr/bin/systemctl", {settings.monitor ? "enable" : "disable", "mok-watch.service"});
	history.record("Configuration applied");
}

static const QString efiRoot = "/sys/firmware/efi/efivars/";
static const QString shimGuid = "-605dab50-e046-4300-abb6-3dd810dd8b23";

static bool busy()
{
	QDir dir(efiRoot);
	require(dir.isReadable() && QFileInfo::exists(efiRoot + "MokListRT" + shimGuid), "Shim MOK variables unavailable");
	for (const auto* name : {"MokNew", "MokDel", "MokAuth", "MokDelAuth", "MokSBState", "MokPW", "MokXNew", "MokXDel"})
	{
		if (QFileInfo::exists(efiRoot + name + shimGuid))
			return true;
	}
	return pending();
}

static void queue(const QList<Key>& missing)
{
	QTemporaryDir directory;
	require(directory.isValid() && QFileInfo::exists(hashPath), "Missing password hash or staging directory");
	QStringList arguments{"--ignore-keyring", "--hash-file", hashPath, "--import"};
	QList<QByteArray> expected;
	for (const auto& key : missing)
	{
		auto path = directory.filePath(key.id() + ".der");
		saveFile(path, key.der);
		arguments.append(path);
		expected.append(key.der);
	}
	require(!busy(), "Another request is pending");
	run("/usr/bin/mokutil", arguments);
	auto actual = signatureList(readFile(efiRoot + "MokNew" + shimGuid));
	std::sort(actual.begin(), actual.end());
	std::sort(expected.begin(), expected.end());
	require(actual == expected && QFileInfo::exists(efiRoot + "MokAuth" + shimGuid), "Pending certificates differ from request");
}

static void check(History& history, const QString& mode)
{
	auto settings = Settings::parse(QJsonDocument::fromJson(readFile(configPath)).object());
	bool boot = mode == "--boot";
	bool manual = mode == "--enroll";
	if (boot && !settings.monitor)
		return;
	if (!secureBoot())
	{
		history.record("Secure Boot disabled");
		QTextStream(stdout) << "Secure Boot disabled" << Qt::endl;
		return;
	}
	QList<Key> missing;
	int checked = 0;
	for (const auto& key : settings.keys)
	{
		if (!key.enabled)
			continue;
		auto status = key.status();
		bool present = status == "Enrolled";
		history.observe(key, present);
		if (status == "Pending")
			history.record("Pending confirmation", key);
		if (!present)
			missing.append(key);
		++checked;
	}
	if (!checked)
	{
		history.record("No certificates selected");
		QTextStream(stdout) << "No certificates selected" << Qt::endl;
		return;
	}
	int attempts = history.attempts();
	auto decision = decide(settings, manual, busy(), attempts, !missing.isEmpty());
	if (missing.isEmpty() && attempts)
		history.setAttempts(0);
	history.record(decision.reason);
	QTextStream(stdout) << decision.reason << Qt::endl;
	if (!decision.queue || (!boot && !manual))
		return;
	if (boot)
		history.setAttempts(attempts + 1);
	try
	{
		queue(missing);
	}
	catch (...)
	{
		for (const auto& key : missing)
			history.record("Request failed", key);
		throw;
	}
	for (const auto& key : missing)
		history.record("Enrollment requested", key);
	if (decision.restart)
	{
		history.record("Automatic reboot requested");
		run("/usr/bin/systemctl", {"--no-block", "reboot"});
	}
	else
		QTextStream(stdout) << "Reboot and confirm in MokManager." << Qt::endl;
}

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	umask(0022);
	QFile lock("/var/lib/mok-watch/lock");
	std::unique_ptr<History> history;
	try
	{
		auto mode = app.arguments().value(1);
		require(geteuid() == 0 && argc == 2, "Administrator privileges required");
		if (mode == "--verify-password")
		{
			verifyPassword();
			return 0;
		}
		require(mode == "--save" || mode == "--check" || mode == "--enroll" ||
			(mode == "--boot" && getppid() == 1 && qEnvironmentVariableIsSet("INVOCATION_ID")), "Invalid operation");
		require(QDir().mkpath("/var/lib/mok-watch") && QDir().mkpath("/etc/mok-watch"), "Cannot create settings directories");
		require(lock.open(QIODevice::ReadWrite) && flock(lock.handle(), LOCK_EX | LOCK_NB) == 0, "Another check is running");
		history = std::make_unique<History>(databasePath, true, mode == "--save");
		if (mode == "--save")
			configure(*history, request());
		else
			check(*history, mode);
		return 0;
	}
	catch (const std::exception& error)
	{
		qCritical().noquote() << error.what();
		if (history)
		{
			try
			{
				history->record("Operation failed. See the system journal for details.");
			}
			catch (const std::exception& storageError)
			{
				qCritical().noquote() << storageError.what();
			}
		}
		return 1;
	}
}
