#include <optional>
#include "history.hpp"
#include "DesktopAppearance.hpp"
#include <QtWidgets>

static QString localTime(const QVariant& time)
{
	return QDateTime::fromString(time.toString(), Qt::ISODate).toLocalTime().toString("yyyy-MM-dd HH:mm:ss");
}

static Key fromFile(const QString& path)
{
	require(QFileInfo(path).isFile(), "Select a regular certificate file");
	auto bytes = readFile(path);
	if (bytes.startsWith("-----BEGIN CERTIFICATE-----"))
	{
		require(bytes.trimmed().endsWith("-----END CERTIFICATE-----") && bytes.count("-----BEGIN") == 1, "Select a single public certificate");
		bytes = QSslCertificate(bytes).toDer();
	}
	Key key{bytes, path};
	key.certificate();
	return key;
}

static QString details(const Key& key)
{
	auto cert = key.certificate();
	return QStringList{key.name(), "Issuer    " + cert.issuerDisplayName(),
		"Expires    " + cert.expiryDate().date().toString(Qt::ISODate), "Source    " + key.source,
		"SHA-256", key.id().left(32) + "\n" + key.id().mid(32)}.join("\n");
}

static QPalette themePalette(const QString& theme, const QPalette& desktop)
{
	if (theme == "System")
		return desktop;
	bool dark = theme == "Dark";
	QPalette palette;
	auto color = [&](QPalette::ColorRole role, const char* night, const char* day)
	{
		palette.setColor(role, QColor(dark ? night : day));
	};
	color(QPalette::Window, "#23262c", "#f3f5f8");
	color(QPalette::Button, "#343942", "#eef1f5");
	color(QPalette::Base, "#191c21", "#ffffff");
	color(QPalette::AlternateBase, "#242830", "#f3f6fa");
	color(QPalette::ToolTipBase, "#343942", "#ffffff");
	color(QPalette::PlaceholderText, "#a9b2c2", "#596577");
	color(QPalette::Link, "#81b8ff", "#175eaa");
	color(QPalette::Highlight, "#245ea5", "#2064b1");
	color(QPalette::Accent, "#69a8fc", "#2064b1");
	color(QPalette::HighlightedText, "#ffffff", "#ffffff");
	color(QPalette::Light, "#4b5360", "#ffffff");
	color(QPalette::Midlight, "#3d434e", "#eef0f4");
	color(QPalette::Mid, "#414854", "#c5ccd6");
	color(QPalette::Dark, "#14171c", "#adb5c2");
	color(QPalette::Shadow, "#0b0d10", "#7c8897");
	for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText, QPalette::ToolTipText})
	{
		color(role, "#edf0f5", "#182334");
		palette.setColor(QPalette::Disabled, role, QColor(dark ? "#939eae" : "#6b7480"));
	}
	return palette;
}

class StatusIndicator : public QLabel
{
	std::optional<bool> _active;

	void render()
	{
		if (!_active.has_value())
			return;
		bool dark = palette().color(QPalette::Window).lightness() < 128;
		QString color = *_active ? (dark ? "#62d994" : "#13753e") : (dark ? "#ff8585" : "#b42331");
		setText(QString("<b style='color:%1; font-size:large'>%2</b>&nbsp; %3")
			.arg(color, *_active ? "✓" : "✗", accessibleName()));
	}

protected:
	void changeEvent(QEvent* event) override
	{
		QLabel::changeEvent(event);
		if (event->type() == QEvent::PaletteChange)
			render();
	}

public:
	void setState(bool active, const QString& on, const QString& off)
	{
		_active = active;
		setAccessibleName(active ? on : off);
		render();
	}

	void setUnknown(const QString& name)
	{
		_active.reset();
		setAccessibleName(name);
		setText("?  " + name);
	}
};

class Window : public QDialog
{
	Settings _settings;
	DesktopAppearance _desktop;
	QComboBox* _theme = new QComboBox;
	QSettings _preferences{"ClemensOSS", "MOK Watch"};
	QPushButton* _apply = nullptr;
	QTableWidget* _certificates = new QTableWidget;
	StatusIndicator* _startup = new StatusIndicator;
	StatusIndicator* _enrollment = new StatusIndicator;
	StatusIndicator* _restart = new StatusIndicator;
	QLabel* _unconfigured = new QLabel("No saved configuration. Add a certificate in Settings and click Apply.");
	QLabel* _attemptSummary = new QLabel;
	QLabel* _lastCheck = new QLabel;
	QLabel* _savedNotice = new QLabel;
	QTableWidget* _keys = new QTableWidget;
	QTableWidget* _events = new QTableWidget;
	QLineEdit* _filter = new QLineEdit;
	QCheckBox* _monitor = new QCheckBox("Monitor certificate enrollment at startup");
	QCheckBox* _automatic = new QCheckBox("Automatically request enrollment of missing keys");
	QCheckBox* _reboot = new QCheckBox("Reboot automatically to confirm enrollment");
	QCheckBox* _reset = new QCheckBox("Reset attempts on Apply");
	QCheckBox* _clear = new QCheckBox("Clear password");
	QSpinBox* _limit = new QSpinBox;
	int _count = 0;
	QLabel* _attempts = new QLabel;
	StatusIndicator* _bootStatus = new StatusIndicator;
	StatusIndicator* _monitorStatus = new StatusIndicator;
	StatusIndicator* _passwordStatus = new StatusIndicator;
	QPushButton* _testPassword;
	QLineEdit* _password = new QLineEdit;
	QLineEdit* _confirm = new QLineEdit;
	QJsonObject _saved;
	QLabel* _guidance = new QLabel;
	QPushButton* _check;
	QPushButton* _enroll;
	bool _passwordSet = false;

	void guard(std::function<void()> action)
	{
		try
		{
			action();
		}
		catch (const std::exception& error)
		{
			QMessageBox message(QMessageBox::Warning, "MOK Watch", QString::fromUtf8(error.what()), QMessageBox::Ok, this);
			message.setTextFormat(Qt::PlainText);
			message.exec();
		}
	}

	QPushButton* button(QBoxLayout* row, const QString& text, std::function<void()> action)
	{
		auto control = new QPushButton(text);
		control->setAutoDefault(false);
		row->addWidget(control);
		connect(control, &QPushButton::clicked, this, [this, action] { guard(action); });
		return control;
	}

	static QToolButton* help(QWidget* field, const QString& name, const QString& explanation)
	{
		auto info = new QToolButton;
		info->setText("ⓘ");
		auto font = info->font();
		font.setPixelSize(info->fontMetrics().height() + 2);
		info->setFont(font);
		info->setAccessibleName("Help for " + name);
		info->setAccessibleDescription(explanation);
		info->setToolTip("<p>" + explanation.toHtmlEscaped() + "</p>");
		field->setToolTip(info->toolTip());
		connect(info, &QToolButton::clicked, info, [info]
		{
			QToolTip::showText(info->mapToGlobal(info->rect().bottomLeft()), info->toolTip(), info, {}, 15000);
		});
		return info;
	}

	static void setupTable(QTableWidget* table, const QStringList& headers)
	{
		table->setColumnCount(headers.size());
		table->setHorizontalHeaderLabels(headers);
		table->setEditTriggers(QAbstractItemView::NoEditTriggers);
		table->setSelectionBehavior(QAbstractItemView::SelectRows);
		table->setSelectionMode(QAbstractItemView::SingleSelection);
		table->verticalHeader()->hide();
		table->verticalHeader()->setDefaultSectionSize(26);
		table->setAlternatingRowColors(true);
		table->horizontalHeader()->setStretchLastSection(true);
	}

	void showHistory()
	{
		_events->setRowCount(0);
		_count = 0;
		_attempts->setText("No history yet");
		if (!QFileInfo::exists(databasePath))
			return;
		History history(databasePath, false);
		_count = history.attempts();
		_attempts->setText(QString("Attempts used     %1").arg(_count));
		auto events = history.query("SELECT time,name,event,hardware,fingerprint FROM events ORDER BY rowid DESC");
		while (events.next())
		{
			int row = _events->rowCount();
			_events->insertRow(row);
			for (int column = 0; column < 5; ++column)
				_events->setItem(row, column, new QTableWidgetItem(column ? events.value(column).toString() : localTime(events.value(0))));
		}
		_events->resizeColumnsToContents();
		filterHistory();
	}

	void filterHistory()
	{
		for (int i = 0; i < _events->rowCount(); ++i)
		{
			QStringList values;
			for (int j = 0; j < _events->columnCount(); ++j)
				values.append(_events->item(i, j)->text());
			_events->setRowHidden(i, !values.join(" ").contains(_filter->text(), Qt::CaseInsensitive));
		}
	}

	bool themeChanged() const
	{
		return _theme->currentText() != _preferences.value("theme", "System").toString();
	}

	void updateRequests()
	{
		bool selected = std::any_of(_settings.keys.cbegin(), _settings.keys.cend(), [](const Key& key) { return key.enabled; });
		bool ready = selected && QFileInfo::exists(configPath) && QFileInfo::exists(databasePath) && !changed();
		_check->setEnabled(ready);
		_enroll->setEnabled(ready && _passwordSet);
		if (_settings.keys.isEmpty())
			_guidance->setText("Choose Add certificate, select a source, verify the fingerprint, then click Apply.");
		else if (!selected)
			_guidance->setText("Select a certificate to check.");
		else if (!ready)
			_guidance->setText("Click Apply before checking or enrolling certificates. Status shows only saved certificates.");
		else if (!_passwordSet)
			_guidance->setText("To request enrollment, set a MOK password and click Apply.");
		_guidance->setVisible(!ready || !_passwordSet);
		_savedNotice->setVisible(changed());
		if (_apply)
			_apply->setEnabled(changed() || themeChanged() || (selected && !QFileInfo::exists(databasePath)));
	}

	void showConfiguration()
	{
		bool configured = QFileInfo::exists(configPath);
		auto saved = configured ? Settings::parse(QJsonDocument::fromJson(readFile(configPath)).object()) : Settings{};
		_unconfigured->setVisible(!configured);
		for (auto* field : QList<QLabel*>{_startup, _enrollment, _restart, _attemptSummary, _lastCheck})
			field->setVisible(configured);
		_startup->setState(saved.monitor, "Startup checks", "Startup checks off");
		_enrollment->setState(saved.automatic, "Automatic enrollment", "Automatic enrollment off");
		_restart->setState(saved.reboot, "Automatic reboot", "Automatic reboot off");
		_attemptSummary->setText(QString("Automatic attempts    %1 of %2 used").arg(_count).arg(saved.limit));
		_lastCheck->setText("Last check    No checks recorded");
		_certificates->setRowCount(0);
		int latest = _events->rowCount();
		for (const Key& key : std::as_const(saved.keys))
		{
			int row = _certificates->rowCount();
			_certificates->insertRow(row);
			auto name = new QTableWidgetItem(key.name());
			name->setToolTip(key.id());
			_certificates->setItem(row, 0, name);
			auto state = new QTableWidgetItem;
			try
			{
				state->setText(key.status());
			}
			catch (const std::exception& error)
			{
				state->setText("Unknown");
				state->setToolTip(error.what());
			}
			_certificates->setItem(row, 1, state);
			QString date = "Unknown";
			for (int i = 0; i < _events->rowCount(); ++i)
			{
				if (_events->item(i, 4)->text() != key.id())
					continue;
				auto event = _events->item(i, 2)->text();
				if (event == "Previously enrolled" || event == "Enrolled" || event == "Missing" || event == "Enrollment confirmed")
					latest = std::min(latest, i);
				if (event == "Enrollment confirmed")
				{
					date = _events->item(i, 0)->text();
					break;
				}
			}
			_certificates->setItem(row, 2, new QTableWidgetItem(date));
			_certificates->setItem(row, 3, new QTableWidgetItem(key.source));
		}
		if (latest < _events->rowCount())
			_lastCheck->setText("Last check    " + _events->item(latest, 0)->text());
		_certificates->resizeColumnsToContents();
	}

	void refresh()
	{
		try
		{
			_bootStatus->setState(secureBoot(), "Secure Boot", "Secure Boot off");
			_bootStatus->setToolTip("Current Secure Boot state reported by mokutil.");
		}
		catch (const std::exception& error)
		{
			_bootStatus->setUnknown("Secure Boot unknown");
			_bootStatus->setToolTip(error.what());
		}
		bool monitoring = QFileInfo::exists("/etc/systemd/system/multi-user.target.wants/mok-watch.service");
		_monitorStatus->setState(monitoring, "Boot monitoring", "Boot monitoring off");
		_monitorStatus->setToolTip("Shows whether the systemd check is enabled for the next boot.");
		_passwordSet = QFileInfo::exists(hashPath);
		_passwordStatus->setState(_passwordSet, "MOK password saved", "No MOK password saved");
		_passwordStatus->setToolTip("Shows whether a password hash is stored on disk. Use Test password to check it.");
		_password->setPlaceholderText(_passwordSet ? "New password (optional)" : "8–16 ASCII letters or digits");
		_testPassword->setEnabled(_passwordSet);
		_clear->setEnabled(_passwordSet);
		updateRequests();
		showHistory();
		showConfiguration();
		QSignalBlocker blocker(_keys);
		_keys->setRowCount(0);
		for (const Key& key : std::as_const(_settings.keys))
		{
			int row = _keys->rowCount();
			_keys->insertRow(row);
			auto name = new QTableWidgetItem(key.name());
			name->setCheckState(key.enabled ? Qt::Checked : Qt::Unchecked);
			name->setToolTip(key.id());
			_keys->setItem(row, 0, name);
			_keys->setItem(row, 1, new QTableWidgetItem(key.id().left(16) + "…"));
			QString source = key.source;
			try
			{
				if (fromFile(key.source).id() != key.id())
					source.prepend("Changed · ");
			}
			catch (const std::exception&)
			{
				source.prepend("Unavailable · ");
			}
			_keys->setItem(row, 2, new QTableWidgetItem(source));
		}
		_keys->resizeColumnsToContents();
	}

	void add(const QString& path)
	{
		if (path.isEmpty())
			return;
		auto key = fromFile(path);
		for (const auto& other : std::as_const(_settings.keys))
			require(key.id() != other.id(), "Certificate already listed");
		QMessageBox dialog(QMessageBox::Question, "Trust this certificate on Apply?", details(key),
			QMessageBox::Yes | QMessageBox::Cancel, this);
		dialog.setTextFormat(Qt::PlainText);
		dialog.setDefaultButton(QMessageBox::Cancel);
		if (dialog.exec() == QMessageBox::Yes)
		{
			_settings.keys.append(key);
			refresh();
		}
	}

	void properties()
	{
		int row = _keys->currentRow();
		require(row >= 0, "Select a certificate first");
		auto key = _settings.keys.at(row);
		QString text = details(key);
		if (QFileInfo::exists(databasePath))
		{
			History history(databasePath, false);
			auto result = history.query("SELECT min(time),max(time) FILTER (WHERE event IN ('Missing','Enrolled','Previously enrolled','Enrollment confirmed')), "
				"sum(event='Enrollment confirmed'),sum(event='Request failed') "
				"FROM events WHERE fingerprint=?", {key.id()});
			if (result.next() && !result.value(0).isNull())
				text += QString("\n\nFirst observed    %1\nLast checked    %2\nConfirmed enrollments    %3\nFailed requests    %4")
					.arg(localTime(result.value(0)), localTime(result.value(1)), result.value(2).toString(), result.value(3).toString());
		}
		QMessageBox dialog(QMessageBox::Information, "Certificate", text, QMessageBox::Ok, this);
		dialog.setTextFormat(Qt::PlainText);
		dialog.setTextInteractionFlags(Qt::TextSelectableByMouse);
		dialog.exec();
	}

	QJsonObject current() const
	{
		auto settings = _settings;
		settings.monitor = _monitor->isChecked();
		settings.automatic = settings.monitor && _automatic->isChecked();
		settings.reboot = settings.automatic && _reboot->isChecked();
		settings.limit = _limit->value();
		return settings.json();
	}

	bool changed()
	{
		return current() != _saved || !_password->text().isEmpty() || !_confirm->text().isEmpty() || _clear->isChecked() || _reset->isChecked();
	}

	void testPassword()
	{
		bool accepted = false;
		auto password = QInputDialog::getText(this, "Test saved MOK password",
			"Enter the MOK password to check against the saved hash.\nAdministrator authentication follows. No settings will change.",
			QLineEdit::Password, {}, &accepted);
		if (!accepted)
			return;
		auto input = QJsonDocument(QJsonObject{{"password", password}}).toJson(QJsonDocument::Compact);
		auto result = run("/usr/bin/pkexec", {"/usr/libexec/mok-watch/mok-watch-helper", "--verify-password"}, input);
		require(result == "match" || result == "mismatch", "Could not verify the saved password.");
		if (result == "match")
			QMessageBox::information(this, "MOK Watch", "The password matches the saved MOK password.");
		else
			QMessageBox::warning(this, "MOK Watch", "The password does not match the saved MOK password.");
	}

	void apply()
	{
		if (changed() || (!themeChanged() && !_settings.keys.isEmpty() && !QFileInfo::exists(databasePath)))
			saveConfiguration();
		if (themeChanged())
		{
			_preferences.setValue("theme", _theme->currentText());
			_preferences.sync();
			require(_preferences.status() == QSettings::NoError, "Cannot save appearance preferences");
		}
		updateRequests();
	}

	void saveConfiguration()
	{
		require(_password->text() == _confirm->text(), "Passwords differ");
		require(_password->text().isEmpty() || QRegularExpression("^[a-zA-Z0-9]{8,16}\\z").match(_password->text()).hasMatch(),
			"Use 8 to 16 ASCII letters or digits for the MOK password");
		auto data = current();
		data["password"] = _password->text();
		data["clear"] = _clear->isChecked();
		data["reset"] = _reset->isChecked();
		run("/usr/bin/pkexec", {"/usr/libexec/mok-watch/mok-watch-helper", "--save"}, QJsonDocument(data).toJson(QJsonDocument::Compact));
		load();
	}

	void request(const QString& mode)
	{
		updateRequests();
		if (!(mode == "--enroll" ? _enroll : _check)->isEnabled())
			return;
		if (mode == "--enroll" && QMessageBox::question(this, "Request enrollment",
			"Queue all missing selected certificates? Confirm in MokManager on your next reboot.",
			QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
			return;
		auto result = run("/usr/bin/pkexec", {"/usr/libexec/mok-watch/mok-watch-helper", mode});
		refresh();
		QMessageBox::information(this, "MOK Watch", QString::fromUtf8(result));
	}

	void load()
	{
		QJsonObject json;
		if (QFileInfo::exists(configPath))
		{
			json = QJsonDocument::fromJson(readFile(configPath)).object();
			_settings = Settings::parse(json);
		}
		_monitor->setChecked(_settings.monitor);
		_automatic->setChecked(_settings.automatic);
		_reboot->setChecked(_settings.reboot);
		_limit->setValue(_settings.limit);
		_reset->setChecked(false);
		_clear->setChecked(false);
		_password->clear();
		_confirm->clear();
		_saved = current();
		refresh();
	}

public:
	bool firstLaunchReady() const
	{
		return !_check->isEnabled() && !_enroll->isEnabled() && !_guidance->isHidden();
	}

	Window()
	{
		setWindowTitle("MOK Watch");
		resize(820, 530);
		auto layout = new QVBoxLayout(this);
		auto tabs = new QTabWidget;
		layout->addWidget(tabs);
		auto overview = new QWidget;
		tabs->addTab(overview, "Status");
		auto summary = new QVBoxLayout(overview);
		auto system = new QGroupBox("System status");
		summary->addWidget(system);
		auto indicators = new QVBoxLayout(system);
		indicators->setSpacing(3);
		for (auto* indicator : {_bootStatus, _monitorStatus, _passwordStatus})
			indicators->addWidget(indicator);
		auto configuration = new QGroupBox("Current configuration");
		summary->addWidget(configuration);
		auto fields = new QVBoxLayout(configuration);
		fields->setSpacing(3);
		for (auto* field : QList<QLabel*>{_unconfigured, _startup, _enrollment, _restart, _attemptSummary, _lastCheck})
			fields->addWidget(field);
		_savedNotice->setText("Unsaved changes in Settings are not shown here.");
		summary->addWidget(_savedNotice);
		setupTable(_certificates, {"Saved certificate", "Status", "Last confirmed enrollment", "Original file"});
		summary->addWidget(_certificates);
		auto page = new QWidget;
		tabs->addTab(page, "Settings");
		auto panel = new QVBoxLayout(page);
		setupTable(_keys, {"Monitor / certificate", "SHA-256 prefix", "Original file"});
		panel->addWidget(_keys);
		connect(_keys, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item)
		{
			_settings.keys[item->row()].enabled = item->checkState() == Qt::Checked;
			QTimer::singleShot(0, this, [this] { guard([this] { refresh(); }); });
		});
		auto row = new QHBoxLayout;
		panel->addLayout(row);
		auto addCertificate = new QPushButton("Add certificate");
		addCertificate->setMinimumWidth(addCertificate->sizeHint().width() + 24);
		addCertificate->setAutoDefault(false);
		auto sources = new QMenu(addCertificate);
		addCertificate->setMenu(sources);
		row->addWidget(addCertificate);
		const QString dkmsPath = "/var/lib/dkms/mok.pub";
		auto dkms = sources->addAction("DKMS signing certificate");
		connect(sources, &QMenu::aboutToShow, this, [this, dkms, dkmsPath]
		{
			QString state;
			try
			{
				const auto der = fromFile(dkmsPath).der;
				for (const Key& key : std::as_const(_settings.keys))
				{
					if (key.der == der)
						state = " (already listed)";
				}
			}
			catch (const std::exception&)
			{
				state = " (unavailable)";
			}
			dkms->setText("DKMS signing certificate — " + dkmsPath + state);
			dkms->setEnabled(state.isEmpty());
		});
		connect(dkms, &QAction::triggered, this, [this, dkmsPath]
		{
			guard([this, dkmsPath] { add(dkmsPath); });
		});
		sources->addAction("Browse for a certificate file…", this, [this]
		{
			guard([this] { add(QFileDialog::getOpenFileName(this, "Select a DER or PEM public certificate")); });
		});
		button(row, "Remove", [this]
		{
			require(_keys->currentRow() >= 0, "Select a certificate first");
			_settings.keys.removeAt(_keys->currentRow());
			refresh();
		});
		button(row, "Properties", [this] { properties(); });
		row->addStretch();
		auto actions = new QHBoxLayout;
		summary->addLayout(actions);
		actions->addStretch();
		_check = button(actions, "Check now", [this] { request("--check"); });
		_enroll = button(actions, "Enroll missing…", [this] { request("--enroll"); });
		_check->setToolTip("Check saved certificates and record the results in History. No enrollment or reboot.");
		_enroll->setToolTip("Queue missing selected certificates now. Reboot manually to confirm them in MokManager.");
		actions->addWidget(help(_check, "manual checks",
			"Check now records enrollment status in History. Refresh only updates the display. "
			"Enroll missing queues a request for your next reboot. Neither action reboots the computer."));
		panel->addWidget(_guidance);
		auto group = new QGroupBox("Boot recovery");
		panel->addWidget(group);
		auto grid = new QGridLayout(group);
		auto option = [grid](int index, QCheckBox* box, const QString& explanation)
		{
			auto line = new QHBoxLayout;
			line->addSpacing(16 * index);
			line->addWidget(box);
			line->addWidget(help(box, box->text(), explanation));
			line->addStretch();
			grid->addLayout(line, index, 0);
		};
		option(0, _monitor, "Check selected certificates before login and record their status in History. "
			"On its own, monitoring never requests enrollment or reboots.");
		option(1, _automatic, "Queue missing certificates from the approved copies using the saved password. "
			"You still confirm in MokManager. With automatic reboot off, this waits for your next restart.");
		option(2, _reboot, "Restart before login only after the queued certificates have been verified. "
			"Choose Enroll MOK and enter the saved password. Skipping confirmation consumes an attempt.");
		grid->setColumnStretch(0, 1);
		grid->setColumnMinimumWidth(1, 16);
		auto updateControls = [this]
		{
			_automatic->setEnabled(_monitor->isChecked());
			bool recovery = _monitor->isChecked() && _automatic->isChecked();
			_reboot->setEnabled(recovery);
			_limit->setEnabled(recovery);
		};
		connect(_monitor, &QCheckBox::toggled, this, updateControls);
		connect(_automatic, &QCheckBox::toggled, this, updateControls);
		updateControls();
		_limit->setRange(1, 5);
		_limit->setPrefix("Maximum attempts    ");
		grid->addWidget(_limit, 0, 2);
		grid->addWidget(help(_limit, "maximum attempts", "Limit automatic requests to 1–5 attempts across all selected keys. "
			"An attempt counts before the import starts, even if it fails. At the limit, boot continues normally."), 0, 3);
		grid->addWidget(_attempts, 1, 2);
		grid->addWidget(_reset, 2, 2);
		grid->addWidget(help(_reset, "reset attempts", "Click Apply to allow automatic retries again. "
			"The count also resets when all selected certificates are confirmed enrolled."), 2, 3);
		auto passwordGroup = new QGroupBox("MOK password");
		panel->addWidget(passwordGroup);
		auto passwordRow = new QHBoxLayout(passwordGroup);
		for (auto* entry : {_password, _confirm})
		{
			entry->setEchoMode(QLineEdit::Password);
			passwordRow->addWidget(entry, 1);
		}
		_confirm->setPlaceholderText("Confirm new password");
		_testPassword = button(passwordRow, "Test password…", [this] { testPassword(); });
		_testPassword->setToolTip("Verify the saved password, ignoring unsaved edits. Requires administrator authentication.");
		passwordRow->addWidget(_clear);
		passwordRow->addWidget(help(_password, "MOK password", "Use 8–16 ASCII letters or digits for MokManager. "
			"Apply saves only a salted hash. Test password checks the saved hash without changing it. "
			"Disable automatic enrollment before clearing the password."));
		connect(_clear, &QCheckBox::toggled, this, [this](bool clear)
		{
			for (auto* field : {_password, _confirm})
			{
				field->clear();
				field->setDisabled(clear);
			}
		});
		auto appearance = new QHBoxLayout;
		panel->addLayout(appearance);
		appearance->addWidget(new QLabel("Appearance"));
		_theme->addItems({"System", "Light", "Dark"});
		_theme->setCurrentText(_preferences.value("theme", "System").toString());
		_theme->setAccessibleName("Appearance");
		_theme->setToolTip("Use the desktop theme or choose a light or dark palette for MOK Watch.");
		appearance->addWidget(_theme);
		appearance->addStretch();
		auto log = new QWidget;
		tabs->addTab(log, "History");
		auto logLayout = new QVBoxLayout(log);
		_filter->setPlaceholderText("Filter by local date, certificate, event, BIOS or fingerprint");
		logLayout->addWidget(_filter);
		connect(_filter, &QLineEdit::textChanged, this, &Window::filterHistory);
		setupTable(_events, {"Local time", "Certificate", "Event", "Motherboard / BIOS", "SHA-256"});
		logLayout->addWidget(_events);
		auto controls = new QHBoxLayout;
		layout->addLayout(controls);
		button(controls, "Refresh", [this] { refresh(); })->setToolTip("Update the display without writing to History.");
		controls->addStretch();
		_apply = button(controls, "Apply", [this] { apply(); });
		button(controls, "OK", [this]
		{
			if (_apply->isEnabled())
				apply();
			accept();
		});
		button(controls, "Cancel", [this] { reject(); });
		for (auto* toggle : {_monitor, _automatic, _reboot, _reset, _clear})
			connect(toggle, &QCheckBox::toggled, this, &Window::updateRequests);
		for (auto* field : {_password, _confirm})
			connect(field, &QLineEdit::textChanged, this, &Window::updateRequests);
		connect(tabs, &QTabWidget::currentChanged, this, [this](int index)
		{
			if (index == 0)
				guard([this] { refresh(); });
		});
		connect(_limit, &QSpinBox::valueChanged, this, &Window::updateRequests);
		auto setTheme = [this, desktop = QApplication::palette()]
		{
			auto palette = themePalette(_desktop.resolve(_theme->currentText()), desktop);
			QApplication::setPalette(palette);
			palette.setColor(QPalette::ButtonText, palette.color(QPalette::Link));
			for (auto* info : findChildren<QToolButton*>())
			{
				if (info->text() == "ⓘ")
					info->setPalette(palette);
			}
			updateRequests();
		};
		connect(&_desktop, &DesktopAppearance::changed, this, [this, setTheme]
		{
			if (_theme->currentText() == "System")
				setTheme();
		});
		connect(_theme, &QComboBox::currentIndexChanged, this, setTheme);
		setTheme();
		load();
	}
};

int main(int argc, char** argv)
{
	QApplication application(argc, argv);
	try
	{
		Window window;
		window.show();
		if (application.arguments().contains("--smoke-test"))
		{
			for (auto* info : window.findChildren<QToolButton*>())
			{
				if (info->text() == "ⓘ" && (info->accessibleName().isEmpty() || info->toolTip().isEmpty()))
					return 1;
			}
			StatusIndicator indicator;
			indicator.setState(false, "On", "Off");
			if (!indicator.text().contains("✗"))
				return 1;
			indicator.setState(true, "On", "Off");
			if (!indicator.text().contains("✓"))
				return 1;
			auto tabs = window.findChild<QTabWidget*>();
			auto theme = window.findChild<QComboBox*>();
			if (!tabs || tabs->count() != 3 || tabs->tabText(0) != "Status" || tabs->tabText(1) != "Settings" || !theme)
				return 1;
			auto initial = theme->currentText();
			theme->setCurrentText("Dark");
			application.processEvents();
			if (window.palette().color(QPalette::Window).lightness() >= 128)
				return 1;
			theme->setCurrentText("Light");
			application.processEvents();
			if (window.palette().color(QPalette::Window).lightness() < 128)
				return 1;
			theme->setCurrentText(initial);
			if (!QFileInfo::exists(configPath) && !window.firstLaunchReady())
				return 1;
			QTimer::singleShot(50, &application, &QCoreApplication::quit);
		}
		return application.exec();
	}
	catch (const std::exception& error)
	{
		QMessageBox::critical(nullptr, "MOK Watch", error.what());
		return 1;
	}
}
