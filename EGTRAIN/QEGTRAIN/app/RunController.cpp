#include "app/RunController.h"
// This header brings in SceneModel.h in the way that the member named signals needs, before the other scene headers do.
#include "editors/SceneDocument.h"
#include "app/DispatchController.h"
#include "app/MainWindowSupport.h"
#include "app/MainWindowTestHooks.h"
#include "app/PathMessages.h"
#include "app/ReplayTrajectories.h"
#include "app/RunOutcome.h"
#include "app/RunResultsDock.h"
#include "app/SceneOutputDirectory.h"
#include "app/StartupTiming.h"
#include "app/UpdateTelemetryController.h"
#include "diagrams/DelayAnalysis.h"
#include "diagrams/DelayAnalysisWindow.h"
#include "diagrams/PassengerComparisonWindow.h"
#include "diagrams/ResultFrame.h"
#include "editors/CountText.h"
#include "editors/ServicePanel.h"
#include "editors/ValidationPanel.h"
#include "scene/SignallingLevelNames.h"
#include "simulation/SimulationRun.h"
#include "util/PlaybackProfiler.h"
#include "util/TimeFormat.h"
#include "widgets/DialogLayout.h"
#include "widgets/UserPrompts.h"
#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QStandardPaths>
#include <QStatusBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
// SceneSession.h holds a pointer to a QMenu that has to be complete.
#include "app/SceneSession.h"
#include <algorithm>
#include <cmath>
#include <exception>
#include <optional>

namespace {

// Frees the storage of `samples`, which clear() keeps.
template <typename T>
void release(std::vector<T>& samples) {
	std::vector<T>().swap(samples);
}

template <typename T>
void release(StepSeries<T>& samples) {
	samples.clear();
}

// Frees the samples that each train of `run` keeps for every step. The completed run holds what the result views need
// as values, and the replay has copied or shares what it needs of the positions and speeds, so nothing reads the samples
// once the run has ended, TrainServicePathDiagram.txt is written and the replay has taken them over. The trains stay, for
// Follow and the canvas.
void releaseTrainSamples(SimulationRun& run) {
	for (Train& train : run.trains) {
		release(train.instant_train_speed);
		release(train.instant_spatial_position);
		release(train.instant_block_section_occupied);
		release(train.instant_train_power_consumption);
		release(train.instant_train_tractive_effort);
		release(train.instant_train_energy_consumption);
		release(train.BX);
		release(train.separationSamples);
	}
}

// The folder that the next run writes to: the one that the user chose, or else the one of the case under its present name.
QString nextOutputFolder(const SceneDocument& document) {
	const std::string& chosen = simulation.nextRunOutputFolder();
	if (chosen.empty() && document.isLoaded())
		return sceneOutputDirectory(document.model().name);
	return QString::fromStdString(chosen.empty() ? initial_variables.OutputMainFolder : chosen);
}

} // namespace

QString completedRunContext(const RunProvenance& provenance) {
	return runContextText(provenance);
}

RunController::RunController(QMainWindow* window, SceneDocument* document, SceneSession* session, RunSelection& selection, Host& host)
	: QObject(window), m_window(window), m_document(document), m_session(session), m_selection(selection), m_host(host),
	  m_startOffsetSeconds(initial_variables.startingSimulationTime) {}

bool RunController::nextRunShowsPassengers() const {
	return initial_variables.PAX_GUI;
}

void RunController::setNextRunShowsPassengers(bool on) {
	initial_variables.PAX_GUI = on;
}

std::optional<double> RunController::durationOverride() const {
	return initial_variables.durationOverride ? std::optional<double>(initial_variables.times) : std::nullopt;
}

bool RunController::caseNamedAtStartup() const {
	return initial_variables.nArgProvided;
}

void RunController::markCaseNamed() {
	initial_variables.nArgProvided = true;
}

QString RunController::settingsCaseName() const {
	return QString::fromStdString(initial_variables.name);
}

// The next run writes to the folder of the scene that the window holds. A folder from Choose
// Output Folder stays in force: the controller applies it to every run it prepares.
void RunController::selectSceneOutputFolder(const std::string& sceneName) {
	if (simulation.nextRunOutputFolder().empty())
		initial_variables.OutputMainFolder = sceneOutputDirectory(sceneName).toStdString();
}

bool RunController::stopRequested() const {
	return m_worker && m_worker->isStopRequested();
}

bool RunController::requestStop() {
	if (!m_worker)
		return false;
	m_worker->requestStop();
	return true;
}

bool RunController::togglePause() {
	if (!m_worker)
		return false;
	if (m_worker->isPauseRequested()) {
		m_worker->requestResume();
		return false;
	}
	m_worker->requestPause();
	return true;
}

void RunController::setDelayMs(int delayMs) {
	if (m_worker)
		m_worker->setDelayMs(delayMs);
}

const QString& RunController::runtimeStatus() const {
	static const QString notBuiltText = QStringLiteral("Not built");
	static const QString readyText = QStringLiteral("Ready");
	static const QString runningText = QStringLiteral("Running");
	static const QString completedText = QStringLiteral("Completed");
	static const QString stoppedText = QStringLiteral("Stopped");
	static const QString failedText = QStringLiteral("Failed");
	switch (m_state) {
		case RunState::NotBuilt:
			return notBuiltText;
		case RunState::Ready:
			return readyText;
		case RunState::Running:
			return runningText;
		case RunState::Completed:
			return completedText;
		case RunState::Stopped:
			return stoppedText;
		case RunState::Failed:
			return failedText;
	}
	return notBuiltText;
}

void RunController::setState(RunState state) {
	m_state = state;
	if (state == RunState::Ready || state == RunState::Running)
		emit loadedDataChanged();
}

bool RunController::hasRawRunResults() {
	for (int i = 0; i < simulation.run().numTrains; ++i)
		if (simulation.run().trains[i].trajectorySize() > 0)
			return true;
	return false;
}

// The trains can survive a scene edit; the state of the run is the ownership boundary for result actions. The samples
// of the trains are freed when the run ends, so the trains themselves stand for the run.
bool RunController::hasRunResults() const {
	return resultsAvailable() && m_completedRun && simulation.run().numTrains > 0;
}

void RunController::showError(const QString& title, const QString& message) {
	UserPrompts([this] { return m_host.dialogsSuppressed(); }).showError(m_window, title, message, true);
}

void RunController::clearSimulationWorker(bool requestStop) {
	if (m_worker && requestStop)
		m_worker->requestStop();
	if (m_workerThread && m_workerThread->isRunning()) {
		m_workerThread->quit();
		m_workerThread->wait();
	}
	for (auto& observation : m_simulationObservations) {
		QObject::disconnect(observation);
		observation = QMetaObject::Connection();
	}
	// The mailbox can still contain the last worker publication after the
	// thread has stopped. Drop it with the other transient playback state so a
	// queued snapshotAvailable callback cannot repaint an old run.
	simulation.takeSimulationSnapshot();
	emit playbackEnded();
	// Retain the final frame for passenger inspection until scene teardown.
	m_worker = nullptr;
	m_workerThread = nullptr;
	m_document->setEditable(true);
	emit runPhaseChanged(RunPhase::Idle);
}

// The Run action always prepares the currently loaded canonical scene first.
void RunController::runCurrent() {
	if (m_worker)
		return;
	if (m_document->isLoaded())
		runScene();
	else
		m_window->statusBar()->showMessage("Open a case first", 5000);
}

namespace {

// One line of the run details for an incident, such as "Incident i1: train breakdown of svc.a #2, from 100 s, no end,
// reduced speed 40 km/h".
QString incidentLine(const SceneIncident& incident) {
	const QString type = QString::fromLatin1(incidentTypeName(incident.type)).replace('_', ' ');
	QString target;
	if (isTrackIncident(incident.type)) {
		if (!incident.sections.empty()) {
			QStringList items;
			for (const std::string& section : incident.sections)
				items << QString::fromStdString(section);
			target = items.join(QStringLiteral(", "));
		} else if (!incident.fromNodeId.empty() || !incident.toNodeId.empty()) {
			target = QStringLiteral("%1 to %2").arg(QString::fromStdString(incident.fromNodeId), QString::fromStdString(incident.toNodeId));
		} else {
			target = QStringLiteral("no track");
		}
	} else {
		target = incident.target.empty() ? QStringLiteral("no target") : QString::fromStdString(incident.target);
		if (incident.hasOccurrence || incident.occurrence != 1)
			target += QStringLiteral(" #%1").arg(incident.occurrence);
	}
	const QString start = QString::number(incident.startSeconds, 'g', 12);
	QString line = QStringLiteral("Incident %1: %2 of %3, ").arg(QString::fromStdString(incident.id), type, target)
		+ (incident.hasEndSeconds || incident.endSeconds != 0.0
				? QStringLiteral("%1 to %2 s").arg(start, QString::number(incident.endSeconds, 'g', 12))
				: QStringLiteral("from %1 s, no end").arg(start));
	if (incident.maxSpeedKmh)
		line += QStringLiteral(", maximum speed %1 km/h").arg(QString::number(*incident.maxSpeedKmh, 'g', 12));
	if (incident.hasReducedSpeed)
		line += QStringLiteral(", reduced speed %1 km/h").arg(QString::number(incident.reducedSpeedKmh, 'g', 12));
	if (incident.terminateAtDestination)
		line += QStringLiteral(", ends its run at the destination");
	if (incident.endAtStation == kEndAtNextStation)
		line += QStringLiteral(", ends its run at the next station");
	else if (!incident.endAtStation.empty())
		line += QStringLiteral(", ends its run at %1").arg(QString::fromStdString(incident.endAtStation));
	return line;
}

} // namespace

QString RunController::runReviewText(bool advanced) const {
	const SceneModel& model = m_document->model();
	const double duration = m_host.serviceOccurrenceDuration();
	const int total = m_host.totalServiceOccurrences();
	const std::vector<SceneIncident>& incidents = m_host.selectedScenarioIncidents();
	const SceneScenario* runScenario = m_selection.selectedScenario(model);
	QStringList lines{QStringLiteral("Case: %1").arg(QString::fromStdString(model.name)),
		QStringLiteral("Scenario: %1").arg(m_host.scenarioContext()),
		// The run leaves out the services of timetable variants that no timetable switch of the scenario names.
		QStringLiteral("Services: %1")
			.arg(static_cast<int>(std::count_if(model.services.begin(), model.services.end(),
				[runScenario](const SceneService& service) { return sceneServiceInRun(runScenario, service); }))),
		QStringLiteral("Run occurrences: ")
			+ ServicePanel::occurrenceSummaryText(total, m_selection.selectedCount(model, duration),
				m_selection.selectedInPeriodCount(model, duration), total),
		QStringLiteral("Compositions: %1").arg(static_cast<int>(model.compositions.size()))};
	if (!incidents.empty())
		lines << QStringLiteral("Incidents: %1").arg(static_cast<int>(incidents.size()));
	if (runScenario && !runScenario->timetableSwitches.empty())
		lines << QStringLiteral("Timetable switches: %1").arg(static_cast<int>(runScenario->timetableSwitches.size()));
	// The level that the run gets, after --signalling-level-override. Without a signalling area no section gets one.
	if (runScenario && runScenario->signallingLevel && !model.signallingAreas.empty())
		lines << QStringLiteral("Signalling level: %1")
					 .arg(QString::fromStdString(signallingLevelName(
						 overriddenSignallingLevel(*runScenario->signallingLevel, initial_variables.signallingLevelOverride))));
	if (const SafetyMarginKindName* margin = runScenario ? safetyMarginKindName(runScenario->safetyMarginKind) : nullptr)
		lines << QStringLiteral("Safety margin: %1").arg(QString::fromLatin1(margin->label));
	if (!advanced)
		return lines.join('\n');
	const QString validation = ValidationPanel::statusText(countDiagnostics(m_session->diagnostics()), true);
	if (!validation.isEmpty())
		lines << QStringLiteral("Validation: ") + validation;
	for (const SceneIncident& incident : incidents)
		lines << incidentLine(incident);
	if (const SceneScenario* scenario = m_host.selectedScenario()) {
		for (const SceneEntranceDelay& delay : scenario->entranceDelays) {
			const auto service = std::find_if(model.services.begin(), model.services.end(),
				[&delay](const SceneService& candidate) { return candidate.id == delay.serviceId; });
			const QString code = service == model.services.end()
				? QString()
				: QString::fromStdString(sceneServiceOccurrenceOperatingCode(*service, delay.occurrence));
			lines << QStringLiteral("Entrance delay: %1 s for %2 #%3%4 at %5")
						 .arg(QString::number(delay.delaySeconds, 'g', 12),
							 delay.serviceId.empty() ? QStringLiteral("no service") : QString::fromStdString(delay.serviceId))
						 .arg(delay.occurrence)
						 .arg(code.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(code),
							 delay.stationId.empty() ? QStringLiteral("no station") : QString::fromStdString(delay.stationId));
		}
	}
	return lines.join('\n');
}

bool RunController::showRunReview() {
	if (m_host.dialogsSuppressed() && !mainWindowTestHooks().askRunReview)
		return true;

	QDialog review(m_window);
	review.setObjectName("runReviewDialog");
	review.setWindowTitle("Run simulation");
	auto* body = new QWidget;
	body->setObjectName("runReviewBody");
	auto* layout = new QVBoxLayout(body);
	layout->setSpacing(8);
	const bool detailsEnabled = m_host.advancedDetailsEnabled();
	const SceneDiagnosticCounts counts = countDiagnostics(m_session->diagnostics());
	const double duration = m_host.serviceOccurrenceDuration();
	const int selectedInPeriod = m_selection.selectedInPeriodCount(m_document->model(), duration);
	const int incidents = static_cast<int>(m_host.selectedScenarioIncidents().size());
	const long long baseSeconds = baseTimeToSeconds(m_document->model().baseTime);
	auto* facts = new QGridLayout();
	facts->setHorizontalSpacing(20);
	facts->setVerticalSpacing(8);
	// The values take the width that the dialog has beyond the facts, so that each name stays next to its value.
	facts->setColumnStretch(1, 1);
	const auto addFact = [&](const QString& label, const QString& value) {
		auto* name = new QLabel(label, body);
		name->setObjectName("runReviewFactLabel");
		auto* fact = new QLabel(value, body);
		fact->setTextFormat(Qt::PlainText);
		fact->setWordWrap(true);
		fact->setObjectName("runReviewFactValue");
		const int row = facts->rowCount();
		facts->addWidget(name, row, 0);
		facts->addWidget(fact, row, 1);
	};
	// A count of zero is left out; the status below says when no train starts.
	if (selectedInPeriod > 0)
		addFact("Trains", QString::number(selectedInPeriod));
	addFact("Start time", QString::fromStdString(formatSimTime(0, baseSeconds)));
	addFact("Duration",
		QString("%1, until %2")
			.arg(RunResultsDock::durationText(static_cast<long long>(duration)),
				QString::fromStdString(formatSimTime(static_cast<long long>(duration), baseSeconds))));
	if (incidents > 0)
		addFact("Incidents", QString::number(incidents));
	layout->addLayout(facts);

	auto* status = new QLabel(body);
	status->setObjectName("runReviewStatus");
	const bool noServicesInPeriod = selectedInPeriod == 0;
	// The validator message names the route sections and tracks without a signalling level.
	QString unsignalledSections;
	for (const SceneDiagnostic& diagnostic : m_session->diagnostics()) {
		if (diagnostic.code == "scene.signalling.level.missing") {
			unsignalledSections = QString::fromStdString(diagnostic.message);
			break;
		}
	}
	// Only something that needs attention has a line; the dialog and its Run button say that the case can run.
	status->setText(noServicesInPeriod
			? QStringLiteral("No selected trains start in this period.")
			: !unsignalledSections.isEmpty()
			? unsignalledSections + QLatin1Char('.')
			: detailsEnabled && counts.warnings > 0
			? countText(counts.warnings, QStringLiteral("validation warning"), QStringLiteral("validation warnings"))
				+ QStringLiteral(". See Case Validation.")
			: QString());
	status->setProperty("warning", !status->text().isEmpty());
	status->setWordWrap(true);
	status->setVisible(!status->text().isEmpty());
	layout->addWidget(status);

	auto* detailsToggle = new QToolButton(body);
	detailsToggle->setText("Run details");
	detailsToggle->setObjectName("runReviewDetailsToggle");
	detailsToggle->setCheckable(true);
	detailsToggle->setArrowType(Qt::RightArrow);
	detailsToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	// The text size of the dialog; macOS gives a tool button a smaller font.
	detailsToggle->setFont(QApplication::font());
	auto* details = new QLabel(body);
	details->setObjectName("runReviewDetails");
	details->setTextFormat(Qt::PlainText);
	details->setWordWrap(true);
	details->setTextInteractionFlags(Qt::TextSelectableByMouse);
	details->setText(runReviewText(detailsEnabled));
	details->setToolTip(QStringLiteral("An occurrence is in the run period when it enters from 0 up to %1 s.")
			.arg(QString::number(duration, 'g', 12)));
	details->hide();
	DialogLayout::connectDetailsToggle(review, detailsToggle, details);
	layout->addWidget(detailsToggle);
	layout->addWidget(details);

	enum ReviewChoice { CancelRun,
		StartRun,
		ShowLoadedData,
		ShowValidation };
	ReviewChoice choice = CancelRun;
	if (detailsEnabled) {
		auto* inspection = new QHBoxLayout;
		auto* loadedButton = new QPushButton("Loaded Data", body);
		auto* validationButton = new QPushButton("Validation", body);
		inspection->addWidget(loadedButton);
		inspection->addWidget(validationButton);
		inspection->addStretch();
		layout->addLayout(inspection);
		connect(loadedButton, &QPushButton::clicked, &review, [&]() {
			choice = ShowLoadedData;
			review.accept();
		});
		connect(validationButton, &QPushButton::clicked, &review, [&]() {
			choice = ShowValidation;
			review.accept();
		});
	}
	// A dialog taller than the body, such as one that the user made larger, keeps the body together at the top.
	layout->addStretch();
	auto* buttons = new QDialogButtonBox(&review);
	buttons->setObjectName("runReviewButtons");
	buttons->addButton(QDialogButtonBox::Cancel)->setObjectName("runReviewCancelButton");
	auto* runButton = buttons->addButton("Run simulation", QDialogButtonBox::AcceptRole);
	runButton->setObjectName("runReviewRunButton");
	runButton->setDefault(true);
	connect(buttons, &QDialogButtonBox::accepted, &review, [&]() {
		choice = StartRun;
		review.accept();
	});
	connect(buttons, &QDialogButtonBox::rejected, &review, &QDialog::reject);
	DialogLayout::install(review, "Run simulation",
		QString("%1 / %2").arg(QString::fromStdString(m_document->model().name), m_host.scenarioContext()),
		body, buttons);
	if (const auto& dialogShown = mainWindowTestHooks().dialogShown)
		dialogShown(review, "runReview");
	review.exec();
	if (const auto& dialogClosed = mainWindowTestHooks().dialogClosed)
		dialogClosed(review, "runReview");
	if (choice == StartRun)
		return true;
	if (choice == ShowLoadedData)
		m_host.showLoadedData();
	else if (choice == ShowValidation)
		m_host.showValidation();
	return false;
}

RunProvenance RunController::captureRunProvenance() const {
	RunProvenance provenance;
	provenance.caseName = m_document->model().name;
	provenance.sceneSchemaVersion = m_document->model().schemaVersion;
	provenance.input = captureSavedInput(m_session->sceneDir().toStdString(),
		m_session->sceneIsBundle() ? "bundle" : "directory", m_document->isDirty(), m_session->savedSceneSha256());
	provenance.appliedScenario = m_selection.appliedScenarioId();
	provenance.baseTimeSeconds = static_cast<double>(initial_variables.startingSimulationTime);
	provenance.durationSeconds = initial_variables.times;
	provenance.timestepSeconds = timestep;
	provenance.bufferSeconds = initial_variables.bufferTime;
	provenance.recoveryPercent = initial_variables.recoveryTimePercentage;
	provenance.paxMode = initial_variables.PAX_GUI ? 1 : 0;
	provenance.randomSeed = initial_variables.randomSeed;
	provenance.signallingLevelOverride = initial_variables.signallingLevelOverride;
	if (const SceneScenario* scenario = sceneRunScenario(m_document->model(), provenance.appliedScenario)) {
		provenance.scenarioSignallingLevel = scenario->signallingLevel;
		provenance.scenarioSafetyMarginKind = scenario->safetyMarginKind;
	}
	provenance.selectedOccurrences.reserve(static_cast<std::size_t>(std::max(0, simulation.run().numTrains)));
	for (int index = 0; index < simulation.run().numTrains; ++index) {
		const Train& train = simulation.run().trains[index];
		provenance.selectedOccurrences.push_back({train.serviceId, train.serviceOccurrence,
			train.operatingCode});
	}
	return provenance;
}

DelayRunSnapshot RunController::completedDelaySnapshot() const {
	DelayRunSnapshot snapshot;
	if (!resultsAvailable() || !m_completedRun || m_completedRun->results.trains.empty())
		return snapshot;
	const CompletedRunData& run = *m_completedRun;
	snapshot.caseRevision = std::to_string(m_document->revision());
	snapshot.scenarioId = m_selection.appliedScenarioId();
	snapshot.baseTimeSeconds = static_cast<double>(baseTimeToSeconds(m_document->model().baseTime));
	snapshot.durationSeconds = std::isfinite(run.settings.horizonSteps)
		? run.settings.horizonSteps
		: 0.0;
	snapshot.timestep = run.settings.timestepSeconds;
	for (const SceneScenario& scenario : m_document->model().scenarios) {
		if (scenario.id != snapshot.scenarioId)
			continue;
		snapshot.hasIncidents = !scenario.incidents.empty();
		snapshot.hasEntranceDelays = !scenario.entranceDelays.empty();
		break;
	}
	snapshot.hasMeasures = run.measuresChangedATrain;
	snapshot.provenance = run.provenance;
	snapshot.run = run.results;
	snapshot.timetable = run.timetable;
	snapshot.hasPassengers = run.settings.hasPassengers;
	snapshot.passengerSummary = run.passengerSummary;
	snapshot.originDestinations = run.originDestinations;
	snapshot.timetableSwitches = run.timetableSwitches;
	snapshot.passengerJourneys = run.passengerJourneys;
	return snapshot;
}

RunController::DelayBaselineState RunController::delayBaselineState(bool resultsShown) const {
	DelayBaselineState state;
	const DelayRunSnapshot current = completedDelaySnapshot();
	state.canSet = resultsShown && !current.scenarioId.empty()
		&& !current.hasIncidents && !current.hasEntranceDelays && !current.hasMeasures;
	state.canCompare = resultsShown && m_delayBaseline.has_value() && differsFromBaseline(*m_delayBaseline, current);
	state.canComparePassengers = resultsShown && m_delayBaseline.has_value()
		&& m_delayBaseline->hasPassengers && current.hasPassengers;

	// The tooltips of the two buttons say why one is disabled.
	if (m_delayBaseline)
		state.feedback = QStringLiteral("Baseline: %1").arg(completedRunContext(m_delayBaseline->provenance));
	else if (!m_delayBaselineStatus.isEmpty())
		state.feedback = m_delayBaselineStatus;
	else
		state.feedback = QStringLiteral("No baseline set");
	return state;
}

void RunController::setDelayBaseline() {
	const DelayRunSnapshot snapshot = completedDelaySnapshot();
	if (snapshot.scenarioId.empty() || snapshot.run.trains.empty()) {
		showError("Delay Baseline Unavailable", "Complete a run with no incidents, entrance delays or measures first.");
		return;
	}
	if (snapshot.hasIncidents || snapshot.hasEntranceDelays || snapshot.hasMeasures) {
		showError("Delay Baseline Rejected", "The delay baseline must have no incidents, no entrance delays and no measures.");
		return;
	}
	m_delayBaseline = snapshot;
	m_delayBaselineStatus.clear();
	m_window->statusBar()->showMessage(QString("Delay baseline set to scenario %1").arg(QString::fromStdString(snapshot.scenarioId)), 5000);
	emit delayBaselineChanged();
}

void RunController::clearDelayBaseline(const QString& reason) {
	if (m_delayBaseline)
		m_delayBaselineStatus = reason;
	else
		m_delayBaselineStatus.clear();
	m_delayBaseline.reset();
}

DelayAnalysisWindow* RunController::openDelayAnalysis() {
	if (!hasRunResults()) {
		m_window->statusBar()->showMessage("Run the case first", 5000);
		return nullptr;
	}
	auto* window = new DelayAnalysisWindow(completedDelaySnapshot(), m_delayBaseline, m_window);
	window->setTelemetryCapture([this] { return m_host.captureTelemetryOperation(); });
	window->setAttribute(Qt::WA_DeleteOnClose);
	window->show();
	return window;
}

PassengerComparisonWindow* RunController::openPassengerComparison() {
	if (!m_delayBaseline) {
		m_window->statusBar()->showMessage("Set a baseline first", 5000);
		return nullptr;
	}
	const DelayRunSnapshot current = completedDelaySnapshot();
	if (current.run.trains.empty()) {
		m_window->statusBar()->showMessage("Run the case first", 5000);
		return nullptr;
	}
	if (!m_delayBaseline->hasPassengers || !current.hasPassengers) {
		m_window->statusBar()->showMessage("Both the baseline and this run need passengers to compare", 5000);
		return nullptr;
	}
	auto* window = new PassengerComparisonWindow(*m_delayBaseline, current, m_window);
	window->setTelemetryCapture([this] { return m_host.captureTelemetryOperation(); });
	window->setAttribute(Qt::WA_DeleteOnClose);
	window->show();
	return window;
}

bool RunController::sceneChanged() {
	if (m_delayBaseline)
		m_delayBaselineStatus = QStringLiteral("Baseline cleared: the case changed");
	m_delayBaseline.reset();
	if (!m_worker)
		return false;
	m_sceneChangedDuringRun = true;
	return true;
}

void RunController::discardResults() {
	setState(RunState::NotBuilt);
	m_runtimeDiagnostics.clear();
	m_sceneChangedDuringRun = false;
	m_selection.clearAppliedScenario();
	m_completedRun.reset();
	m_pendingRunProvenance = RunProvenance();
}

void RunController::sceneWillBeReplaced() {
	m_lastRunSelectedOccurrences = 0;
	m_lastRunTotalOccurrences = 0;
	m_lastRunSelectedInPeriodOccurrences = 0;
}

// starts EGTRAIN simulation on a worker thread
void RunController::startSimulation(const telemetry::OperationObservation& operation) {
	if (m_worker)
		return; // already running

	emit runStarting();

	// create worker and thread; sync slider before run() starts
	m_worker = new SimulationWorker();
	m_document->setEditable(false);
	m_worker->setDelayMs(m_host.stepDelayMs());
	emit runPanelsChanged();
	m_workerThread = new QThread(this);
	m_worker->moveToThread(m_workerThread);

	// when the thread starts, begin the simulation
	connect(m_workerThread, &QThread::started, m_worker, &SimulationWorker::run);
	// when simulation finishes on the worker, handle results on main thread
	connect(m_worker, &SimulationWorker::simulationFinished, this, [this, worker = m_worker]() {
		// A stopped run can leave a queued completion after another case opens.
		if (worker && worker == m_worker)
			onSimulationFinished();
		runDeferredAction();
	});
	// clean up when thread finishes
	connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
	connect(m_workerThread, &QThread::finished, m_workerThread, &QObject::deleteLater);

	if (m_host.telemetryActive()) {
		const auto observationStep = mainWindowTestHooks().observationStep;
		const auto rollback = [this]() noexcept {
			for (auto& connection : m_simulationObservations) {
				QObject::disconnect(connection);
				connection = QMetaObject::Connection();
			}
		};
		// Telemetry is optional. Its allocation/connection failures cannot stop Run.
		try {
			if (observationStep) observationStep(0);
			auto observation = std::make_shared<telemetry::SimulationObservation>(operation);
			simulationObservation(ObservationSlot::Rejected) = connect(
				&simulation, &DispatchController::executionRejected, &simulation,
				[observation] { observation->reject(telemetry::Error::InvalidInput); }, Qt::DirectConnection);
			if (observationStep) observationStep(1);
			simulationObservation(ObservationSlot::Began) = connect(
				&simulation, &DispatchController::executionBegan, &simulation,
				[observation] { observation->begin(); }, Qt::DirectConnection);
			if (observationStep) observationStep(2);
			simulationObservation(ObservationSlot::Returned) = connect(
				&simulation, &DispatchController::executionReturned, &simulation,
				[observation](qint64 elapsedMs, bool cancelled) {
					observation->finish(
						cancelled ? telemetry::SimulationObservation::Outcome::Cancelled : telemetry::SimulationObservation::Outcome::Completed,
						elapsedMs);
				},
				Qt::DirectConnection);
			simulationObservation(ObservationSlot::Failed) = connect(
				&simulation, &DispatchController::executionFailed, &simulation,
				[observation](qint64 elapsedMs) {
					observation->finish(telemetry::SimulationObservation::Outcome::Failed, elapsedMs, telemetry::Error::InternalFailure);
				},
				Qt::DirectConnection);
			if (observationStep) observationStep(3);
			if (!simulationObservation(ObservationSlot::Rejected) || !simulationObservation(ObservationSlot::Began)
				|| !simulationObservation(ObservationSlot::Returned) || !simulationObservation(ObservationSlot::Failed))
				rollback();
		} catch (...) {
			rollback();
		}
	}
	// A slot of workerReady can connect to the worker, so it runs before the thread starts.
	emit workerReady();
	m_workerThread->start();
	emit runPhaseChanged(RunPhase::Running);
}

bool RunController::deferUntilRunStopped(std::function<void()> action) {
	if (!m_worker)
		return false;
	m_afterRunAction = std::move(action);
	m_worker->requestStop();
	emit runPhaseChanged(RunPhase::Stopping);
	m_window->statusBar()->showMessage(QStringLiteral("Stopping simulation..."));
	return true;
}

void RunController::runDeferredAction() {
	if (m_worker || !m_afterRunAction)
		return;
	const std::function<void()> action = std::move(m_afterRunAction);
	m_afterRunAction = nullptr;
	action();
}

// handle simulation completion on the main thread
void RunController::onSimulationFinished() {
	try {
		finishRun();
	} catch (...) {
		// What waited for the run is forgotten: the error is reported first, and the user can ask again.
		m_afterRunAction = nullptr;
		if (m_worker)
			clearSimulationWorker(false);
		emit runEnded();
		throw;
	}
}

void RunController::finishRun() {
	m_host.endFollowing();
	if (PlaybackProfiler::enabled() && PlaybackProfiler::instance().frozen()) {
		PlaybackProfiler::instance().emitRecords(true);
		clearSimulationWorker(false);
		QCoreApplication::exit(0);
		return;
	}
	// Why an exception ended the run, or empty.
	const QString failure = QString::fromStdString(simulation.lastRunError());
	RunEnd end;
	end.failed = !failure.isEmpty();
	end.stopRequested = m_worker && m_worker->isStopRequested();
	end.lastStageCompleted = simulation.lastRunCompleted();
	end.sceneChangedDuringRun = m_sceneChangedDuringRun;
	end.hasTrajectories = hasRawRunResults();
	m_sceneChangedDuringRun = false;
	const RunOutcome outcome = classifyRunOutcome(end);
	const bool stoppedByUser = outcome.discard == RunDiscard::Stopped;
	if (outcome.resultsKept())
		setState(RunState::Completed);
	else
		setState(stoppedByUser ? RunState::Stopped : RunState::Failed);
	// Why the results of the run could not be kept. The run then ends as one without results.
	std::optional<QString> captureFailure;
	if (resultsAvailable()) {
		// Freeze result values before a subsequent run replaces the runtime trains.
		try {
			if (m_beforeResultCapture)
				m_beforeResultCapture();
			m_completedRun = std::make_shared<const CompletedRunData>(
				captureCompletedRun(simulation.run(), &m_document->model(), m_startOffsetSeconds, m_pendingRunProvenance));
		} catch (const std::exception& error) {
			captureFailure = QString::fromUtf8(error.what());
		} catch (...) {
			captureFailure = QStringLiteral("unknown error");
		}
		if (captureFailure)
			setState(RunState::Failed);
	}
	// The completed run holds its own copy of the passenger history, and PassengerEvents.txt was written on the thread of the run,
	// so the copy of the run is freed here instead of with the next run.
	simulation.mutableRun().passengerHistory.clear();
	if (resultsAvailable()) {
		emit resultsKept();
	} else {
		m_pendingRunProvenance = RunProvenance();
		m_completedRun.reset();
		emit resultsDiscarded(stoppedByUser, outcome.discard == RunDiscard::SceneChanged);
	}
	m_pendingRunProvenance = RunProvenance();
	emit loadedDataChanged();

	if (m_host.runFinished())
		return;

	// Why TrainServicePathDiagram.txt could not be written, or empty.
	QString diagramFailure;
	if (!outcome.stopped && !end.failed)
		diagramFailure = QString::fromStdString(simulation.printLastTrainServicePathDiagram());

	emit runProgressEnded();
	const QString status = outcome.discard == RunDiscard::SceneChanged
		? QStringLiteral("Results discarded: the case changed during the run")
		: outcome.discard == RunDiscard::Failed	 ? QStringLiteral("Simulation failed")
		: outcome.discard == RunDiscard::Stopped ? QStringLiteral("Simulation stopped")
		: !resultsAvailable()					 ? QStringLiteral("Simulation ended without results")
		: !diagramFailure.isEmpty()				 ? QStringLiteral("Simulation complete, but TrainServicePathDiagram.txt could not be written")
												 : QStringLiteral("Simulation complete");
	m_window->statusBar()->showMessage(status);
	// The Run Results dock raised by resultsKept is the completion notice;
	// diagram entries switch on here instead of a modal prompt chain.
	// cleanup thread
	clearSimulationWorker(false);
	const bool replayable = resultsAvailable() && !outcome.stopped;
	GuiReplayHistory replay;
	if (replayable) {
		replay = simulation.takeReplayCandidate();
		// A history that is empty (no snapshots) or oversize can never replay, so it takes no samples.
		if (!replay.empty())
			replay.setTrains(makeGuiReplayTrains(simulation.run(), replayTrajectoriesOf(m_completedRun)));
	} else {
		simulation.resetReplayCandidate();
	}
	// After the replay has taken what it needs of the samples.
	releaseTrainSamples(simulation.mutableRun());
	if (replayable)
		m_host.replayReady(std::move(replay));
	emit runEnded();
	// The track preview that replaces a run without results cleared the status bar.
	if (!resultsAvailable())
		m_window->statusBar()->showMessage(status);
	if (!failure.isEmpty())
		showError(QStringLiteral("Simulation Failed"),
			QStringLiteral("The run stopped because of an error:\n\n%1").arg(failure));
	if (captureFailure)
		showError(QStringLiteral("Cannot Keep Run Results"),
			QStringLiteral("The run completed, but its results could not be kept because of an internal error:\n\n%1").arg(*captureFailure));
	if (!diagramFailure.isEmpty())
		showError(QStringLiteral("Cannot Write Run Output"),
			QStringLiteral("The run completed, but TrainServicePathDiagram.txt was not written:\n\n%1").arg(diagramFailure));

	emit runSettled();
}

// The choice is stored in the controller and applied when the next run is prepared, so the
// folder of a run that is already active never changes.
void RunController::chooseOutputFolder() {
	QString dir = QFileDialog::getExistingDirectory(m_window, "Set Output Folder", nextOutputFolder(*m_document));
	if (dir.isEmpty())
		return;
	QDir().mkpath(dir);
	simulation.setNextRunOutputFolder(dir.toStdString());
	m_window->statusBar()->showMessage(path_message::outputFolder(dir), 4000);
}

void RunController::openOutputFolder() {
	const QString folder = nextOutputFolder(*m_document);
	const QString title = QStringLiteral("Cannot Open Output Folder");
	if (!QDir(folder).exists())
		showError(title, path_message::outputFolderMissing(folder));
	else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
		showError(title, path_message::outputFolderNotOpened(folder));
}

void RunController::runScene() {
	const auto operation = m_host.captureTelemetryOperation();
	if (!m_document->isLoaded())
		return;

	if (!selectPlaybackProfileScenario(m_document->model(), m_selection))
		return;

	m_host.validateScene();
	if (hasErrors(m_session->diagnostics())) {
		operation.failure(telemetry::Operation::Simulation, telemetryDiagnosticError(m_session->diagnostics()));
		showError("Cannot Run Case", ValidationPanel::statusText(countDiagnostics(m_session->diagnostics()), false) + QStringLiteral("\n\nFix the errors in Case Validation."));
		return;
	}
	m_selection.pruneExcluded(m_document->model(), m_host.serviceOccurrenceDuration());
	m_lastRunTotalOccurrences = m_host.totalServiceOccurrences();
	m_lastRunSelectedOccurrences = m_selection.selectedCount(m_document->model(), m_host.serviceOccurrenceDuration());
	m_lastRunSelectedInPeriodOccurrences = m_selection.selectedInPeriodCount(m_document->model(), m_host.serviceOccurrenceDuration());
	if (m_lastRunSelectedOccurrences <= 0) {
		operation.failure(telemetry::Operation::Simulation, telemetry::Error::InvalidInput);
		showError("Cannot Run Case", "Select at least one occurrence on the Run occurrences tab of Services.");
		return;
	}
	if (!showRunReview())
		return;

	emit runPreparing();
	selectSceneOutputFolder(m_document->model().name);
	QString outputPath = QString::fromStdString(initial_variables.OutputMainFolder);
	if (outputPath.isEmpty() || QDir(outputPath).isRelative()) {
		QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
		if (base.isEmpty())
			base = QDir::homePath() + "/EGTRAIN";
		outputPath = QDir(base).absoluteFilePath(outputPath.isEmpty() ? "Output" : outputPath);
		QDir().mkpath(outputPath);
		initial_variables.OutputMainFolder = outputPath.toStdString();
	}
	// The output folder is made before the last run is let go, so a folder that cannot be made leaves that run, its
	// results, its replay and its canvas as they were.
	if (const std::optional<SceneDiagnostic> failure = simulation.makeNextRunOutputFolders()) {
		operation.failure(telemetry::Operation::Simulation, telemetryDiagnosticError({*failure}));
		const QString message = QString::fromStdString(failure->message);
		m_window->statusBar()->showMessage(QStringLiteral("Run not started: %1").arg(message));
		showError("Cannot Run Case", message);
		return;
	}
	m_host.teardownForRun();
	initial_variables.GUI = 1;
	m_host.invalidateRunResults();
	m_selection.applySelectedScenario();
	const SceneRunSelection selection = m_selection.selectedOccurrences(m_document->model(), m_host.serviceOccurrenceDuration());
	bool timingIdentityOk = true;
	const std::vector<SceneDiagnostic> diagnostics = m_host.timedPreparation(
		[&]() -> std::vector<SceneDiagnostic> {
			try {
				return simulation.prepareScene(m_document->model(), m_selection.scenarioId(), selection);
			} catch (const std::exception& error) {
				simulation.resetState();
				SceneDiagnostic diagnostic;
				diagnostic.code = "run.prepare.exception";
				diagnostic.message = std::string("Cannot prepare the run: ") + error.what();
				return {diagnostic};
			}
		},
		timingIdentityOk);
	m_runtimeDiagnostics = diagnostics;
	if (hasErrors(diagnostics)) {
		operation.failure(telemetry::Operation::Simulation, telemetryDiagnosticError(diagnostics));
		setState(RunState::Failed);
		emit sceneActionsChanged();
		m_host.validateScene();
		// As at the end of a run without results, the panels follow and the window draws the track preview in place of the
		// canvas that teardownForRun cleared, which clears the status bar.
		emit runPanelsChanged();
		const QString message = firstDiagnosticMessage(diagnostics);
		m_window->statusBar()->showMessage(QStringLiteral("Run not started: %1").arg(message));
		showError("Cannot Run Case", message);
		return;
	}
	setState(RunState::Ready);
	initial_variables.startingSimulationTime = baseTimeToSeconds(m_document->model().baseTime);
	m_startOffsetSeconds = initial_variables.startingSimulationTime;
	m_pendingRunProvenance = captureRunProvenance();

	m_host.buildRunCanvas();
	configurePlaybackProfile(m_document->model(), m_selection.appliedScenarioId(), initial_variables.PAX_GUI,
		static_cast<int>(initial_variables.times));
	if (m_host.startupTimingHoldsRun(timingIdentityOk))
		return;

	// scene stays loaded; only the case-study load path clears it
	m_session->updateSceneWindowTitle();
	emit caseLayersChanged();
	emit sceneActionsChanged();

	setState(RunState::Running);
	startSimulation(operation);
	m_window->statusBar()->showMessage(QStringLiteral("Running"));
}
