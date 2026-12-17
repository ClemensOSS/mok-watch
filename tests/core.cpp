#include "history.hpp"

static void expectFailure(std::function<void()> action)
{
	try
	{
		action();
	}
	catch (const std::runtime_error&)
	{
		return;
	}
	throw std::runtime_error("Expected operation to be rejected");
}

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	Settings settings;
	settings.monitor = settings.automatic = settings.reboot = true;
	for (int limit = 1; limit <= 5; ++limit)
	{
		settings.limit = limit;
		for (int attempts = 0; attempts <= 6; ++attempts)
		{
			auto decision = decide(settings, false, false, attempts, true);
			require(decision.queue == (attempts < limit) && decision.restart == decision.queue, "Retry limit");
			require(!decide(settings, false, true, attempts, true).queue, "Pending request");
			require(!decide(settings, false, false, attempts, false).queue, "Healthy");
			require(!decide(settings, true, false, attempts, true).restart, "Manual reboot");
		}
	}
	settings.automatic = false;
	require(!decide(settings, false, false, 0, true).queue, "Disabled");
	auto data = QByteArray::fromHex("06000000a159c0a5e494a74a87b5ab155c2bf0722e0000000000000012000000");
	data += QByteArray(16, 0) + "AB";
	require(signatureList(data + data.mid(4)) == QList<QByteArray>{"AB", "AB"}, "Multiple signatures");
	expectFailure([&] { signatureList(data.chopped(1)); });
	QTemporaryDir directory;
	History history(directory.filePath("test.db"), true, true);
	history.setAttempts(1);
	History reopened(directory.filePath("test.db"), false);
	require(reopened.attempts() == 1, "Counter must survive reopening");
	run("/usr/bin/openssl", {"req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes",
		"-keyout", "/dev/null", "-subj", "/CN=Example", "-outform", "DER", "-out", directory.filePath("test.der")});
	Key key{readFile(directory.filePath("test.der")), "test.der"};
	settings.keys.append(key);
	require(Settings::parse(settings.json()).keys.first().der == key.der, "Approved copy round trip");
	auto tampered = settings.json();
	auto entry = tampered["keys"].toArray().first().toObject();
	entry["sha256"] = "invalid";
	tampered["keys"] = QJsonArray{entry};
	expectFailure([&] { Settings::parse(tampered); });
	settings.keys.append(key);
	expectFailure([&] { Settings::parse(settings.json()); });
	history.observe(key, true);
	history.observe(key, true);
	history.observe(key, false);
	history.observe(key, true);
	history.observe(key, true);
	auto events = reopened.query("SELECT event FROM events WHERE fingerprint=? ORDER BY rowid", {key.id()});
	for (const auto* expected : {"Previously enrolled", "Enrolled", "Missing", "Enrollment confirmed", "Enrolled"})
		require(events.next() && events.value(0) == expected, "Only a missing-to-enrolled transition confirms enrollment");
	require(!events.next(), "Unexpected event");
	history.query("UPDATE state SET attempts=-1");
	expectFailure([&] { history.attempts(); });
	return 0;
}
