#include "history.hpp"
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

class Window : public QDialog
{
	Settings _settings;
	QTableWidget* _keys = new QTableWidget;
	QTableWidget* _events = new QTableWidget;
	QLineEdit* _filter = new QLineEdit;
	QCheckBox* _monitor = new QCheckBox("Check selected certificates before login");
	QCheckBox* _automatic = new QCheckBox("Request enrollment of missing certificates");
	QCheckBox* _reboot = new QCheckBox("Reboot automatically after verifying the request");
	QCheckBox* _reset = new QCheckBox("Reset attempts on Apply");
	QCheckBox* _clear = new QCheckBox("Clear password");
	QSpinBox* _limit = new QSpinBox;
	QLabel* _attempts = new QLabel;
	QLabel* _status = new QLabel;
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
		_attempts->setText("No history yet");
		if (!QFileInfo::exists(databasePath))
			return;
		History history(databasePath, false);
		_attempts->setText(QString("%1 used").arg(history.attempts()));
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

	void updateRequests()
	{
		bool selected = std::any_of(_settings.keys.cbegin(), _settings.keys.cend(), [](const Key& key) { return key.enabled; });
		bool ready = selected && QFileInfo::exists(configPath) && QFileInfo::exists(databasePath) && !changed();
		_check->setEnabled(ready);
		_enroll->setEnabled(ready && _passwordSet);
		if (_settings.keys.isEmpty())
			_guidance->setText("Choose Add DKMS or Add…, verify the certificate, then click Apply.");
		else if (!selected)
			_guidance->setText("Select a certificate to check.");
		else if (!ready)
			_guidance->setText("Click Apply before checking or enrolling certificates. Refresh previews their current status.");
		else if (!_passwordSet)
			_guidance->setText("To request enrollment, set a MOK password and click Apply.");
		_guidance->setVisible(!ready || !_passwordSet);
	}

	void refresh()
	{
		QString boot = "Unknown";
		try
		{
			boot = secureBoot() ? "Enabled" : "Disabled";
		}
		catch (const std::exception& error)
		{
			_status->setToolTip(error.what());
		}
		auto unit = QFileInfo("/etc/systemd/system/multi-user.target.wants/mok-watch.service");
		_status->setText("Secure Boot    " + boot + "          Boot monitoring    " + (unit.exists() ? "Enabled" : "Disabled"));
		updateRequests();
		showHistory();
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
			_keys->setItem(row, 1, state);
			QString date = "Unknown";
			for (int i = 0; i < _events->rowCount(); ++i)
			{
				if (_events->item(i, 4)->text() == key.id() && _events->item(i, 2)->text() == "Enrollment confirmed")
				{
					date = _events->item(i, 0)->text();
					break;
				}
			}
			_keys->setItem(row, 2, new QTableWidgetItem(date));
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
			_keys->setItem(row, 3, new QTableWidgetItem(source));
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

	void apply()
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
		_passwordSet = json["passwordSet"].toBool();
		_password->setPlaceholderText(_passwordSet ? "Configured · leave blank to keep" : "8–16 ASCII letters or digits");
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
		layout->addWidget(_status);
		auto tabs = new QTabWidget;
		layout->addWidget(tabs);
		auto page = new QWidget;
		tabs->addTab(page, "Certificates");
		auto panel = new QVBoxLayout(page);
		setupTable(_keys, {"Monitor / certificate", "Status", "Last confirmed enrollment", "Original file"});
		panel->addWidget(_keys);
		connect(_keys, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item)
		{
			_settings.keys[item->row()].enabled = item->checkState() == Qt::Checked;
			QTimer::singleShot(0, this, [this] { guard([this] { refresh(); }); });
		});
		auto row = new QHBoxLayout;
		panel->addLayout(row);
		button(row, "Add…", [this] { add(QFileDialog::getOpenFileName(this, "Select public certificate")); });
		button(row, "Add DKMS", [this] { add("/var/lib/dkms/mok.pub"); });
		button(row, "Remove", [this]
		{
			require(_keys->currentRow() >= 0, "Select a certificate first");
			_settings.keys.removeAt(_keys->currentRow());
			refresh();
		});
		button(row, "Properties", [this] { properties(); });
		row->addStretch();
		_check = button(row, "Check now", [this] { request("--check"); });
		_enroll = button(row, "Enroll missing…", [this] { request("--enroll"); });
		panel->addWidget(_guidance);
		auto group = new QGroupBox("Boot recovery");
		panel->addWidget(group);
		auto grid = new QGridLayout(group);
		grid->addWidget(_monitor, 0, 0);
		grid->addWidget(_automatic, 1, 0);
		grid->addWidget(_reboot, 2, 0);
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
		grid->addWidget(_limit, 0, 1);
		grid->addWidget(_attempts, 0, 2);
		grid->addWidget(_reset, 1, 1, 1, 2);
		auto passwordRow = new QHBoxLayout;
		panel->addLayout(passwordRow);
		passwordRow->addWidget(new QLabel("MOK password"));
		for (auto* entry : {_password, _confirm})
		{
			entry->setEchoMode(QLineEdit::Password);
			passwordRow->addWidget(entry, 1);
		}
		_confirm->setPlaceholderText("Confirm new password");
		passwordRow->addWidget(_clear);
		connect(_clear, &QCheckBox::toggled, this, [this](bool clear)
		{
			for (auto* field : {_password, _confirm})
			{
				field->clear();
				field->setDisabled(clear);
			}
		});
		panel->addWidget(new QLabel("Use a dedicated password. Confirm enrollment in MokManager at the next boot."));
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
		button(controls, "Refresh", [this] { refresh(); });
		controls->addStretch();
		button(controls, "Apply", [this] { apply(); });
		button(controls, "OK", [this]
		{
			if (changed())
				apply();
			accept();
		});
		button(controls, "Cancel", [this] { reject(); });
		for (auto* toggle : {_monitor, _automatic, _reboot, _reset, _clear})
			connect(toggle, &QCheckBox::toggled, this, &Window::updateRequests);
		for (auto* field : {_password, _confirm})
			connect(field, &QLineEdit::textChanged, this, &Window::updateRequests);
		connect(_limit, &QSpinBox::valueChanged, this, &Window::updateRequests);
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
