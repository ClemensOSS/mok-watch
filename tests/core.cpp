#include "history.hpp"
#include "core.hpp"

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
	try
	{
		signatureList(data.chopped(1));
		return 1;
	}
	catch (const std::runtime_error&)
	{
	}
	QTemporaryDir directory;
	History history(directory.filePath("test.db"), true, true);
	history.setAttempts(1);
	History reopened(directory.filePath("test.db"), false);
	require(reopened.attempts() == 1, "Counter must survive reopening");
	return 0;
}
