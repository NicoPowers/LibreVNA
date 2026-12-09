#include "agentapi.h"
#include "agentlog.h"

#include "appwindow.h"
#include "csv.h"
#include "mode.h"
#include "modehandler.h"
#include "preferences.h"
#include "scpi.h"
#include "screenshot.h"
#include "touchstone.h"
#include "Calibration/calibration.h"
#include "CustomWidgets/tilewidget.h"
#include "Device/devicedriver.h"
#include "Device/devicelog.h"
#include "SpectrumAnalyzer/spectrumanalyzer.h"
#include "Traces/Marker/marker.h"
#include "Traces/Marker/markergroup.h"
#include "Traces/Marker/markermodel.h"
#include "Traces/Math/tracemath.h"
#include "Traces/trace.h"
#include "Traces/tracemodel.h"
#include "Traces/traceplot.h"
#include "Util/util.h"
#include "VNA/Deembedding/deembedding.h"
#include "VNA/vna.h"

#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QTimer>
#include <QToolBar>
#include <cmath>
#include <limits>

namespace {

QString mathTypeName(TraceMath::Type type)
{
    switch (type) {
    case TraceMath::Type::MedianFilter: return "Median filter";
    case TraceMath::Type::TDR: return "TDR";
    case TraceMath::Type::DFT: return "DFT";
    case TraceMath::Type::Expression: return "Custom Expression";
    case TraceMath::Type::TimeGate: return "Time Gate";
    case TraceMath::Type::TimeDomainGating: return "Time Domain Gating";
    default: return "Unknown";
    }
}

TraceMath::Type parseMathType(const QString &raw)
{
    const QString s = raw.trimmed().toLower().remove(' ').remove('_').remove('-');
    if (s == "medianfilter" || s == "median") return TraceMath::Type::MedianFilter;
    if (s == "tdr") return TraceMath::Type::TDR;
    if (s == "dft") return TraceMath::Type::DFT;
    if (s == "expression" || s == "customexpression") return TraceMath::Type::Expression;
    if (s == "timegate" || s == "gate") return TraceMath::Type::TimeGate;
    if (s == "timedomangating" || s == "timedomaingating" || s == "gating") return TraceMath::Type::TimeDomainGating;
    return TraceMath::Type::Last;
}

QString mathStatusName(TraceMath::Status st)
{
    switch (st) {
    case TraceMath::Status::Ok: return "ok";
    case TraceMath::Status::Warning: return "warning";
    case TraceMath::Status::Error: return "error";
    }
    return "unknown";
}

Marker::Type parseMarkerType(const QString &raw)
{
    const QString s = raw.trimmed().toLower().remove(' ').remove('_').remove('-').remove('/');
    if (s == "manual") return Marker::Type::Manual;
    if (s == "maximum" || s == "max") return Marker::Type::Maximum;
    if (s == "minimum" || s == "min") return Marker::Type::Minimum;
    if (s == "delta") return Marker::Type::Delta;
    if (s == "peaktable" || s == "peaks") return Marker::Type::PeakTable;
    if (s == "negativepeaktable" || s == "negpeaks") return Marker::Type::NegativePeakTable;
    if (s == "lowpass") return Marker::Type::Lowpass;
    if (s == "highpass") return Marker::Type::Highpass;
    if (s == "bandpass") return Marker::Type::Bandpass;
    if (s == "toi" || s == "toiip3" || s == "ip3") return Marker::Type::TOI;
    if (s == "phasenoise") return Marker::Type::PhaseNoise;
    if (s == "p1db" || s == "1dbcompression") return Marker::Type::P1dB;
    if (s == "flatness") return Marker::Type::Flatness;
    return Marker::Type::Last;
}

QString traceSourceName(Trace::Source src)
{
    switch (src) {
    case Trace::Source::Live: return "Live";
    case Trace::Source::File: return "File";
    case Trace::Source::Math: return "Math";
    case Trace::Source::Calibration: return "Calibration";
    default: return "Unknown";
    }
}

QString calInterpolationName(Calibration::InterpolationType t)
{
    switch (t) {
    case Calibration::InterpolationType::Unchanged: return "unchanged";
    case Calibration::InterpolationType::Exact: return "exact";
    case Calibration::InterpolationType::Interpolate: return "interpolate";
    case Calibration::InterpolationType::Extrapolate: return "extrapolate";
    case Calibration::InterpolationType::NoCalibration: return "none";
    }
    return "unknown";
}

QVariant jsonToQVariant(const nlohmann::json &v)
{
    if (v.is_boolean()) return QVariant(v.get<bool>());
    if (v.is_number_integer()) return QVariant(static_cast<qlonglong>(v.get<int64_t>()));
    if (v.is_number_unsigned()) return QVariant(static_cast<qulonglong>(v.get<uint64_t>()));
    if (v.is_number_float()) return QVariant(v.get<double>());
    if (v.is_string()) return QVariant(QString::fromStdString(v.get<std::string>()));
    return QVariant();
}

nlohmann::json qVariantToJson(const QVariant &v)
{
    if (!v.isValid() || v.isNull()) return nullptr;
    switch (v.metaType().id()) {
    case QMetaType::Bool: return v.toBool();
    case QMetaType::Int: return v.toInt();
    case QMetaType::UInt: return v.toUInt();
    case QMetaType::LongLong: return static_cast<int64_t>(v.toLongLong());
    case QMetaType::ULongLong: return static_cast<uint64_t>(v.toULongLong());
    case QMetaType::Double:
    case QMetaType::Float: {
        double d = v.toDouble();
        return std::isfinite(d) ? nlohmann::json(d) : nlohmann::json(nullptr);
    }
    case QMetaType::QColor: return v.value<QColor>().name().toStdString();
    default: return v.toString().toStdString();
    }
}

} // namespace

AgentAPI::AgentAPI(AppWindow *window, QObject *parent)
    : QObject(parent)
    , appWindow(window)
{
}

nlohmann::json AgentAPI::ok(const nlohmann::json &result)
{
    return {
        {"ok", true},
        {"result", result},
    };
}

nlohmann::json AgentAPI::err(const QString &code, const QString &message)
{
    return {
        {"ok", false},
        {"error", {
            {"code", code.toStdString()},
            {"message", message.toStdString()},
        }},
    };
}

nlohmann::json AgentAPI::safeDouble(double v)
{
    if (std::isfinite(v)) {
        return v;
    }
    return nullptr;
}

Mode *AgentAPI::resolveMode(const nlohmann::json &params) const
{
    auto *mh = appWindow->getModeHandler();
    if (!mh) return nullptr;
    if (params.contains("mode")) {
        const auto &m = params["mode"];
        if (m.is_number_integer()) {
            int idx = m.get<int>();
            auto modes = mh->getModes();
            if (idx >= 0 && idx < static_cast<int>(modes.size())) {
                return modes[idx];
            }
            return nullptr;
        }
        if (m.is_string()) {
            QString name = QString::fromStdString(m.get<std::string>());
            for (auto *mode : mh->getModes()) {
                if (mode->getName().compare(name, Qt::CaseInsensitive) == 0) {
                    return mode;
                }
            }
            QString upper = name.toUpper();
            if (upper == "VNA") return mh->findFirstOfType(Mode::Type::VNA);
            if (upper == "SA" || upper == "SPECTRUM" || upper == "SPECTRUMANALYZER") return mh->findFirstOfType(Mode::Type::SA);
            if (upper == "SG" || upper == "GEN" || upper == "GENERATOR") return mh->findFirstOfType(Mode::Type::SG);
            return nullptr;
        }
    }
    return mh->getActiveMode();
}

VNA *AgentAPI::resolveVNA(const nlohmann::json &params) const
{
    auto *m = resolveMode(params);
    if (m && m->getType() == Mode::Type::VNA) {
        return static_cast<VNA *>(m);
    }
    if (!params.contains("mode") && appWindow->getModeHandler()) {
        auto *firstVna = appWindow->getModeHandler()->findFirstOfType(Mode::Type::VNA);
        if (firstVna) {
            return static_cast<VNA *>(firstVna);
        }
    }
    return nullptr;
}

TraceModel *AgentAPI::traceModelForMode(Mode *mode) const
{
    if (!mode) return nullptr;
    if (mode->getType() == Mode::Type::VNA) {
        return &static_cast<VNA *>(mode)->traceModel;
    }
    if (mode->getType() == Mode::Type::SA) {
        return &static_cast<SpectrumAnalyzer *>(mode)->traceModel;
    }
    return nullptr;
}

MarkerModel *AgentAPI::markerModelForMode(Mode *mode) const
{
    if (!mode) return nullptr;
    if (mode->getType() == Mode::Type::VNA) {
        return static_cast<VNA *>(mode)->markerModel;
    }
    if (mode->getType() == Mode::Type::SA) {
        return static_cast<SpectrumAnalyzer *>(mode)->markerModel;
    }
    return nullptr;
}

TileWidget *AgentAPI::tilesForMode(Mode *mode) const
{
    if (!mode) return nullptr;
    if (mode->getType() == Mode::Type::VNA) {
        return static_cast<VNA *>(mode)->tiles;
    }
    if (mode->getType() == Mode::Type::SA) {
        return static_cast<SpectrumAnalyzer *>(mode)->tiles;
    }
    return nullptr;
}

Trace *AgentAPI::findTrace(TraceModel *model, const nlohmann::json &params, const char *nameKey, const char *indexKey) const
{
    if (!model) return nullptr;
    auto traces = model->getTraces();
    if (params.contains(indexKey) && params[indexKey].is_number_integer()) {
        int idx = params[indexKey].get<int>();
        if (idx >= 0 && idx < static_cast<int>(traces.size())) {
            return traces[idx];
        }
        return nullptr;
    }
    if (params.contains(nameKey) && params[nameKey].is_string()) {
        QString name = QString::fromStdString(params[nameKey].get<std::string>());
        for (auto *t : traces) {
            if (t->name() == name) return t;
        }
        for (auto *t : traces) {
            if (t->name().compare(name, Qt::CaseInsensitive) == 0) return t;
        }
    }
    return nullptr;
}

Marker *AgentAPI::findMarker(MarkerModel *model, const nlohmann::json &params) const
{
    if (!model) return nullptr;
    auto markers = model->getMarkers();
    if (params.contains("index") && params["index"].is_number_integer()) {
        int idx = params["index"].get<int>();
        if (idx >= 0 && idx < static_cast<int>(markers.size())) {
            return markers[idx];
        }
        return nullptr;
    }
    if (params.contains("number") && params["number"].is_number_integer()) {
        int num = params["number"].get<int>();
        for (auto *m : markers) {
            if (m->getNumber() == num) return m;
        }
    }
    return nullptr;
}

void AgentAPI::collectGraphs(TileWidget *tile, const QString &path, std::vector<GraphEntry> &out) const
{
    if (!tile) return;
    if (tile->isSplit) {
        collectGraphs(tile->child1, path + "/0", out);
        collectGraphs(tile->child2, path + "/1", out);
    } else if (tile->hasContent && tile->content) {
        GraphEntry entry;
        entry.index = static_cast<int>(out.size());
        entry.path = path;
        entry.tile = tile;
        entry.plot = tile->content;
        out.push_back(entry);
    }
}

nlohmann::json AgentAPI::serializeTrace(Trace *t, int index) const
{
    nlohmann::json mathArr = nlohmann::json::array();
    const auto &ops = t->getMathOperations();
    for (size_t i = 0; i < ops.size(); ++i) {
        auto *op = ops[i].math;
        if (op->getType() == TraceMath::Type::Last) {
            continue;
        }
        mathArr.push_back({
            {"index", i},
            {"type", mathTypeName(op->getType()).toStdString()},
            {"description", op->description().toStdString()},
            {"enabled", ops[i].enabled},
            {"status", mathStatusName(op->getStatus()).toStdString()},
            {"status_description", op->getStatus() == TraceMath::Status::Ok ? std::string("") : op->getStatusDescription().toStdString()},
            {"settings", op->toJSON()},
        });
    }

    nlohmann::json j = {
        {"index", index},
        {"name", t->name().toStdString()},
        {"hash", t->toHash()},
        {"source", traceSourceName(t->getSource()).toStdString()},
        {"color", t->color().name().toStdString()},
        {"visible", t->isVisible()},
        {"paused", t->isPaused()},
        {"reflection", t->isReflection()},
        {"velocity_factor", t->velocityFactor()},
        {"reference_impedance", t->getReferenceImpedance()},
        {"domain", TraceMath::dataTypeToString(t->outputType()).toStdString()},
        {"samples", t->size()},
        {"min_x", t->size() > 0 ? safeDouble(t->minX()) : nlohmann::json(nullptr)},
        {"max_x", t->size() > 0 ? safeDouble(t->maxX()) : nlohmann::json(nullptr)},
        {"deembedding_available", t->deembeddingAvailable()},
        {"deembedding_active", t->isDeembeddingActive()},
        {"math_enabled", t->mathEnabled()},
        {"math", mathArr},
    };
    if (t->getSource() == Trace::Source::Live) {
        j["parameter"] = t->liveParameter().toStdString();
        j["live_type"] = Trace::TypeToString(t->liveType()).toStdString();
    } else if (t->getSource() == Trace::Source::File) {
        j["filename"] = t->getFilename().toStdString();
        j["file_parameter"] = t->getFileParameter();
    } else if (t->getSource() == Trace::Source::Math) {
        j["formula"] = t->getMathFormula().toStdString();
        j["formula_error"] = t->getMathFormulaError().toStdString();
    }
    return j;
}

nlohmann::json AgentAPI::serializeMarker(Marker *m, int index) const
{
    nlohmann::json formats = nlohmann::json::object();
    for (auto f : m->applicableFormats()) {
        QString fname = Marker::formatToString(f);
        if (!fname.isEmpty()) {
            formats[fname.toStdString()] = m->readableData(f).toStdString();
        }
    }
    nlohmann::json graphFormats = nlohmann::json::array();
    for (auto f : m->getGraphDisplayFormats()) {
        graphFormats.push_back(Marker::formatToString(f).toStdString());
    }
    nlohmann::json helpers = nlohmann::json::array();
    const auto &hm = m->getHelperMarkers();
    for (size_t i = 0; i < hm.size(); ++i) {
        helpers.push_back(serializeMarker(hm[i], static_cast<int>(i)));
    }

    auto d = m->getData();
    double mag = std::abs(d);
    double db = Util::SparamTodB(d);
    double phaseDeg = std::arg(d) * 180.0 / M_PI;

    nlohmann::json j = {
        {"index", index},
        {"number", m->getNumber()},
        {"suffix", m->getSuffix().toStdString()},
        {"trace", m->getTrace() ? nlohmann::json(m->getTrace()->name().toStdString()) : nlohmann::json(nullptr)},
        {"type", m->readableType().toStdString()},
        {"visible", m->isVisible()},
        {"position", safeDouble(m->getPosition())},
        {"position_text", m->readablePosition().toStdString()},
        {"settings_text", m->readableSettings().toStdString()},
        {"domain", TraceMath::dataTypeToString(m->getDomain()).toStdString()},
        {"unit", m->domainToUnit().toStdString()},
        {"restrict", m->restrictPosition},
        {"min_position", safeDouble(m->minPosition)},
        {"max_position", safeDouble(m->maxPosition)},
        {"group", m->getGroup() ? nlohmann::json(m->getGroup()->getNumber()) : nlohmann::json(nullptr)},
        {"delta_number", m->delta ? nlohmann::json(m->delta->getNumber()) : nlohmann::json(nullptr)},
        {"table_format", Marker::formatToString(m->formatTable).toStdString()},
        {"graph_formats", graphFormats},
        {"raw", {
            {"real", safeDouble(d.real())},
            {"imag", safeDouble(d.imag())},
            {"mag", safeDouble(mag)},
            {"db", safeDouble(db)},
            {"phase_deg", safeDouble(phaseDeg)},
        }},
        {"formats", formats},
        {"helpers", helpers},
    };
    return j;
}

nlohmann::json AgentAPI::serializeGraph(const GraphEntry &g) const
{
    nlohmann::json traceList = nlohmann::json::array();
    for (const auto &kv : g.plot->traces) {
        if (kv.first) {
            traceList.push_back({
                {"name", kv.first->name().toStdString()},
                {"enabled", kv.second},
            });
        }
    }
    return {
        {"index", g.index},
        {"path", g.path.toStdString()},
        {"type", TracePlot::TypeToString(g.plot->getType()).toStdString()},
        {"title", g.plot->title.toStdString()},
        {"limits_passing", g.plot->getLimitPassing()},
        {"geometry", {
            {"x", g.plot->x()},
            {"y", g.plot->y()},
            {"width", g.plot->width()},
            {"height", g.plot->height()},
        }},
        {"traces", traceList},
        {"settings", g.plot->toJSON()},
    };
}

nlohmann::json AgentAPI::serializeCalibration(VNA *vna) const
{
    auto &cal = vna->cal;
    auto ct = cal.getCaltype();
    auto interp = cal.getInterpolation(vna->settings.Freq.start, vna->settings.Freq.stop, vna->settings.npoints);

    nlohmann::json measArr = nlohmann::json::array();
    for (size_t i = 0; i < cal.measurements.size(); ++i) {
        auto *m = cal.measurements[i];
        unsigned int pts = m->numPoints();
        nlohmann::json portsArr = nlohmann::json::array();
        for (auto p : m->getPorts()) portsArr.push_back(p);
        measArr.push_back({
            {"index", i},
            {"type", CalibrationMeasurement::Base::TypeToString(m->getType()).toStdString()},
            {"ports", portsArr},
            {"points", pts},
            {"ready", m->readyForCalculation()},
            {"min_freq", pts == 0 ? nlohmann::json(nullptr) : safeDouble(m->minFreq())},
            {"max_freq", pts == 0 ? nlohmann::json(nullptr) : safeDouble(m->maxFreq())},
        });
    }

    nlohmann::json avail = nlohmann::json::array();
    for (auto a : Calibration::getAvailableCalibrations()) {
        if (a.type == Calibration::Type::None) continue;
        avail.push_back({
            {"short", a.getShortString().toStdString()},
            {"description", a.getReadableDescription().toStdString()},
            {"can_compute", cal.canCompute(a)},
        });
    }

    return {
        {"active", ct.type != Calibration::Type::None},
        {"type", ct.getShortString().toStdString()},
        {"description", ct.getReadableDescription().toStdString()},
        {"file", cal.getCurrentCalibrationFile().toStdString()},
        {"valid_device", cal.getValidDevice().toStdString()},
        {"min_freq", cal.getNumPoints() > 0 ? safeDouble(cal.getMinFreq()) : nlohmann::json(nullptr)},
        {"max_freq", cal.getNumPoints() > 0 ? safeDouble(cal.getMaxFreq()) : nlohmann::json(nullptr)},
        {"points", cal.getNumPoints()},
        {"interpolation", calInterpolationName(interp).toStdString()},
        {"unsaved_changes", cal.hasUnsavedChanges()},
        {"measuring", vna->CalibrationMeasurementActive()},
        {"measurements", measArr},
        {"available", avail},
    };
}

nlohmann::json AgentAPI::dispatch(const QString &method, const nlohmann::json &params)
{
    if (method == "ping") return handlePing(params);
    if (method == "help" || method == "methods") return handleHelp(params);
    if (method == "info" || method == "status") return handleInfo(params);
    if (method == "quit") return handleQuit(params);

    if (method == "scpi.exec") return handleScpiExec(params);
    if (method == "scpi.batch") return handleScpiBatch(params);
    if (method == "scpi.list") return handleScpiList(params);

    if (method == "screenshot") return handleScreenshot(params);

    if (method == "logs.get") return handleLogsGet(params);
    if (method == "logs.clear") return handleLogsClear(params);

    if (method == "state.get") return handleStateGet(params);
    if (method == "state.set") return handleStateSet(params);
    if (method == "state.save") return handleStateSave(params);
    if (method == "state.load") return handleStateLoad(params);
    if (method == "state.reset") return handleStateReset(params);

    if (method == "device.list") return handleDeviceList(params);
    if (method == "device.connect") return handleDeviceConnect(params);
    if (method == "device.disconnect") return handleDeviceDisconnect(params);

    if (method == "modes.list") return handleModesList(params);
    if (method == "modes.activate") return handleModesActivate(params);
    if (method == "modes.preset") return handleModesPreset(params);

    if (method == "preferences.get") return handlePreferencesGet(params);
    if (method == "preferences.set") return handlePreferencesSet(params);

    if (method == "vna.get") return handleVnaGet(params);
    if (method == "vna.set") return handleVnaSet(params);

    if (method == "traces.list") return handleTracesList(params);
    if (method == "traces.get") return handleTracesGet(params);
    if (method == "traces.data") return handleTracesData(params);
    if (method == "traces.create") return handleTracesCreate(params);
    if (method == "traces.update") return handleTracesUpdate(params);
    if (method == "traces.delete") return handleTracesDelete(params);
    if (method == "traces.import") return handleTracesImport(params);
    if (method == "traces.export") return handleTracesExport(params);

    if (method == "math.list") return handleMathList(params);
    if (method == "math.add") return handleMathAdd(params);
    if (method == "math.update") return handleMathUpdate(params);
    if (method == "math.remove") return handleMathRemove(params);
    if (method == "math.swap") return handleMathSwap(params);

    if (method == "markers.list") return handleMarkersList(params);
    if (method == "markers.create") return handleMarkersCreate(params);
    if (method == "markers.update") return handleMarkersUpdate(params);
    if (method == "markers.delete") return handleMarkersDelete(params);
    if (method == "markers.clear") return handleMarkersClear(params);

    if (method == "graphs.list") return handleGraphsList(params);
    if (method == "graphs.get") return handleGraphsGet(params);
    if (method == "graphs.set") return handleGraphsSet(params);
    if (method == "graphs.set_trace") return handleGraphsSetTrace(params);
    if (method == "graphs.layout.get") return handleGraphsLayoutGet(params);
    if (method == "graphs.layout.set") return handleGraphsLayoutSet(params);

    if (method == "calibration.status") return handleCalibrationStatus(params);
    if (method == "calibration.load") return handleCalibrationLoad(params);
    if (method == "calibration.save") return handleCalibrationSave(params);
    if (method == "calibration.activate") return handleCalibrationActivate(params);
    if (method == "calibration.deactivate") return handleCalibrationDeactivate(params);
    if (method == "calibration.reset") return handleCalibrationReset(params);
    if (method == "calibration.match_span") return handleCalibrationMatchSpan(params);
    if (method == "calibration.import_error_terms") return handleCalibrationImportErrorTerms(params);
    if (method == "calibration.import_measurements") return handleCalibrationImportMeasurements(params);
    if (method == "calibration.kit.get") return handleCalibrationKitGet(params);
    if (method == "calibration.kit.set") return handleCalibrationKitSet(params);

    if (method == "deembedding.get") return handleDeembeddingGet(params);
    if (method == "deembedding.set") return handleDeembeddingSet(params);
    if (method == "deembedding.apply_to_traces") return handleDeembeddingApplyToTraces(params);

    if (method == "ui.get") return handleUiGet(params);
    if (method == "ui.set") return handleUiSet(params);

    return err("unknown_method", QString("Unknown method: %1").arg(method));
}

nlohmann::json AgentAPI::handlePing(const nlohmann::json &)
{
    return ok({
        {"pong", true},
        {"pid", QCoreApplication::applicationPid()},
        {"version", appWindow->getAppVersion().toStdString()},
        {"git_hash", appWindow->getAppGitHash().toStdString()},
        {"gui_visible", AppWindow::showGUI() && appWindow->isVisible()},
    });
}

nlohmann::json AgentAPI::handleHelp(const nlohmann::json &)
{
    return ok({
        {"methods", {
            "ping", "help", "info", "quit",
            "scpi.exec", "scpi.batch", "scpi.list",
            "screenshot",
            "logs.get", "logs.clear",
            "state.get", "state.set", "state.save", "state.load", "state.reset",
            "device.list", "device.connect", "device.disconnect",
            "modes.list", "modes.activate", "modes.preset",
            "preferences.get", "preferences.set",
            "vna.get", "vna.set",
            "traces.list", "traces.get", "traces.data", "traces.create", "traces.update", "traces.delete", "traces.import", "traces.export",
            "math.list", "math.add", "math.update", "math.remove", "math.swap",
            "markers.list", "markers.create", "markers.update", "markers.delete", "markers.clear",
            "graphs.list", "graphs.get", "graphs.set", "graphs.set_trace", "graphs.layout.get", "graphs.layout.set",
            "calibration.status", "calibration.load", "calibration.save", "calibration.activate", "calibration.deactivate", "calibration.reset", "calibration.match_span", "calibration.import_error_terms", "calibration.import_measurements", "calibration.kit.get", "calibration.kit.set",
            "deembedding.get", "deembedding.set", "deembedding.apply_to_traces",
            "ui.get", "ui.set",
        }},
    });
}

nlohmann::json AgentAPI::handleInfo(const nlohmann::json &params)
{
    nlohmann::json devJson = nullptr;
    if (auto *dev = appWindow->getDevice()) {
        auto info = dev->getInfo();
        devJson = {
            {"connected", true},
            {"serial", dev->getSerial().toStdString()},
            {"driver", dev->getDriverName().toStdString()},
            {"firmware_version", info.firmware_version.toStdString()},
            {"hardware_version", info.hardware_version.toStdString()},
            {"status", dev->getStatus().toStdString()},
            {"flags", {
                {"overload", dev->asserted(DeviceDriver::Flag::Overload)},
                {"unlocked", dev->asserted(DeviceDriver::Flag::Unlocked)},
                {"unlevel", dev->asserted(DeviceDriver::Flag::Unlevel)},
                {"ext_ref", dev->asserted(DeviceDriver::Flag::ExtRef)},
            }},
            {"limits", {
                {"vna", {
                    {"ports", info.Limits.VNA.ports},
                    {"min_freq", info.Limits.VNA.minFreq},
                    {"max_freq", info.Limits.VNA.maxFreq},
                    {"min_ifbw", info.Limits.VNA.minIFBW},
                    {"max_ifbw", info.Limits.VNA.maxIFBW},
                    {"max_points", info.Limits.VNA.maxPoints},
                    {"min_dbm", info.Limits.VNA.mindBm},
                    {"max_dbm", info.Limits.VNA.maxdBm},
                    {"max_dwell_time", info.Limits.VNA.maxDwellTime},
                }},
            }},
        };
    } else {
        devJson = {{"connected", false}};
    }

    auto *mh = appWindow->getModeHandler();
    auto *activeMode = mh ? mh->getActiveMode() : nullptr;

    nlohmann::json modesArr = nlohmann::json::array();
    if (mh) {
        auto modes = mh->getModes();
        for (size_t i = 0; i < modes.size(); ++i) {
            modesArr.push_back({
                {"index", i},
                {"name", modes[i]->getName().toStdString()},
                {"type", Mode::TypeToName(modes[i]->getType()).toStdString()},
                {"active", modes[i] == activeMode},
            });
        }
    }

    nlohmann::json vnaSummary = nullptr;
    nlohmann::json calSummary = nullptr;
    nlohmann::json deembedSummary = nullptr;
    if (auto *vna = resolveVNA(params)) {
        vnaSummary = handleVnaGet(params)["result"];
        calSummary = serializeCalibration(vna);
        deembedSummary = {
            {"active", vna->deembedding_active},
            {"count", vna->deembedding.getOptions().size()},
        };
    }

    size_t traceCount = 0;
    size_t markerCount = 0;
    size_t graphCount = 0;
    if (auto *tm = traceModelForMode(activeMode)) traceCount = tm->getTraces().size();
    if (auto *mm = markerModelForMode(activeMode)) markerCount = mm->getMarkers().size();
    if (auto *tw = tilesForMode(activeMode)) {
        std::vector<GraphEntry> ge;
        collectGraphs(tw, "0", ge);
        graphCount = ge.size();
    }

    return ok({
        {"version", appWindow->getAppVersion().toStdString()},
        {"git_hash", appWindow->getAppGitHash().toStdString()},
        {"pid", QCoreApplication::applicationPid()},
        {"gui_visible", AppWindow::showGUI() && appWindow->isVisible()},
        {"active_mode", activeMode ? nlohmann::json(activeMode->getName().toStdString()) : nlohmann::json(nullptr)},
        {"modes", modesArr},
        {"device", devJson},
        {"statusbar", {
            {"connection", appWindow->lConnectionStatus.text().toStdString()},
            {"device_info", appWindow->lDeviceInfo.text().toStdString()},
            {"setup_name", appWindow->lSetupName.text().toStdString()},
            {"mode_info", appWindow->lModeInfo.text().toStdString()},
        }},
        {"counts", {
            {"traces", traceCount},
            {"markers", markerCount},
            {"graphs", graphCount},
        }},
        {"vna", vnaSummary},
        {"calibration", calSummary},
        {"deembedding", deembedSummary},
    });
}

nlohmann::json AgentAPI::handleQuit(const nlohmann::json &)
{
    QTimer::singleShot(50, appWindow, [w = appWindow]() {
        w->close();
        QCoreApplication::quit();
    });
    return ok({{"closing", true}});
}

nlohmann::json AgentAPI::handleScpiExec(const nlohmann::json &params)
{
    if (!params.contains("command") || !params["command"].is_string()) {
        return err("invalid_params", "Missing string 'command'");
    }
    QString cmd = QString::fromStdString(params["command"].get<std::string>());
    AgentLogBuffer::instance().append("scpi", "info", cmd);
    QStringList errors;
    QStringList outputs = appWindow->getSCPI()->executeDirect(cmd, &errors);

    nlohmann::json outArr = nlohmann::json::array();
    for (const auto &s : outputs) outArr.push_back(s.toStdString());
    nlohmann::json errArr = nlohmann::json::array();
    for (const auto &s : errors) errArr.push_back(s.toStdString());

    return ok({
        {"command", cmd.toStdString()},
        {"outputs", outArr},
        {"errors", errArr},
        {"response", outputs.size() == 1 ? nlohmann::json(outputs[0].toStdString()) : nlohmann::json(outputs.join("\n").toStdString())},
    });
}

nlohmann::json AgentAPI::handleScpiBatch(const nlohmann::json &params)
{
    if (!params.contains("commands") || !params["commands"].is_array()) {
        return err("invalid_params", "Missing array 'commands'");
    }
    nlohmann::json results = nlohmann::json::array();
    for (const auto &item : params["commands"]) {
        if (!item.is_string()) {
            return err("invalid_params", "Every entry in 'commands' must be a string");
        }
        auto single = handleScpiExec({{"command", item.get<std::string>()}});
        results.push_back(single["result"]);
    }
    return ok({{"results", results}});
}

nlohmann::json AgentAPI::handleScpiList(const nlohmann::json &)
{
    QStringList errors;
    QStringList outputs = appWindow->getSCPI()->executeDirect("*LST?", &errors);
    nlohmann::json cmds = nlohmann::json::array();
    if (!outputs.isEmpty()) {
        for (const auto &line : outputs[0].split('\n', Qt::SkipEmptyParts)) {
            cmds.push_back(line.trimmed().toStdString());
        }
    }
    return ok({{"commands", cmds}, {"count", cmds.size()}});
}

nlohmann::json AgentAPI::handleScreenshot(const nlohmann::json &params)
{
    QString target = QString::fromStdString(params.value("target", std::string("window")));
    QString format = QString::fromStdString(params.value("format", std::string("png"))).toLower();
    QString path = params.contains("path") && params["path"].is_string()
        ? QString::fromStdString(params["path"].get<std::string>())
        : QString();
    bool includeBase64 = params.value("base64", path.isEmpty());

    QSize overrideSize;
    if (params.contains("width") && params.contains("height") &&
        params["width"].is_number_integer() && params["height"].is_number_integer()) {
        overrideSize = QSize(params["width"].get<int>(), params["height"].get<int>());
    }

    QWidget *widget = nullptr;
    auto *mode = resolveMode(params);
    const QString targetLower = target.toLower();
    if (targetLower == "window" || targetLower == "app" || targetLower == "main") {
        widget = appWindow;
    } else if (targetLower == "graphs" || targetLower == "central" || targetLower == "plots") {
        widget = mode ? mode->central : appWindow->getCentral();
    } else if (targetLower.startsWith("graph:") || targetLower.startsWith("plot:")) {
        bool okIdx = false;
        int idx = targetLower.section(':', 1).toInt(&okIdx);
        auto *tiles = tilesForMode(mode);
        if (!okIdx || !tiles) {
            return err("invalid_target", QString("Invalid graph target: %1").arg(target));
        }
        std::vector<GraphEntry> graphs;
        collectGraphs(tiles, "0", graphs);
        if (idx < 0 || idx >= static_cast<int>(graphs.size())) {
            return err("not_found", QString("Graph index %1 out of range (count=%2)").arg(idx).arg(graphs.size()));
        }
        widget = graphs[idx].plot;
    } else {
        return err("invalid_target", QString("Unknown screenshot target '%1'. Use 'window', 'graphs', or 'graph:<index>'.").arg(target));
    }

    if (!widget) {
        return err("not_found", "Target widget is not available");
    }

    if (!path.isEmpty() && !params.contains("format")) {
        if (path.endsWith(".svg", Qt::CaseInsensitive)) {
            format = "svg";
        } else {
            format = "png";
        }
    }

    QByteArray bytes;
    QString renderErr;
    QSize actualSize;
    if (!RenderWidgetToBytes(widget, format, bytes, &renderErr, overrideSize, &actualSize)) {
        return err("render_failed", renderErr.isEmpty() ? "Failed to render widget" : renderErr);
    }

    if (!path.isEmpty()) {
        QFileInfo fi(path);
        if (!fi.dir().exists()) {
            fi.dir().mkpath(".");
        }
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly)) {
            return err("io_error", QString("Could not write screenshot to %1: %2").arg(path, f.errorString()));
        }
        f.write(bytes);
        f.close();
    }

    nlohmann::json res = {
        {"target", target.toStdString()},
        {"format", format.toStdString()},
        {"width", actualSize.width()},
        {"height", actualSize.height()},
        {"bytes", bytes.size()},
    };
    if (!path.isEmpty()) {
        res["path"] = QFileInfo(path).absoluteFilePath().toStdString();
    }
    if (includeBase64) {
        res["base64"] = bytes.toBase64().toStdString();
    }
    return ok(res);
}

nlohmann::json AgentAPI::handleLogsGet(const nlohmann::json &params)
{
    QString source = QString::fromStdString(params.value("source", std::string("all")));
    uint64_t sinceSeq = params.value("since_seq", static_cast<uint64_t>(0));
    int limit = params.value("limit", 200);
    QString level = QString::fromStdString(params.value("level", std::string("")));
    QString contains = QString::fromStdString(params.value("contains", std::string("")));
    return ok(AgentLogBuffer::instance().query(source, sinceSeq, limit, level, contains));
}

nlohmann::json AgentAPI::handleLogsClear(const nlohmann::json &params)
{
    QString source = QString::fromStdString(params.value("source", std::string("all")));
    AgentLogBuffer::instance().clear(source);
    if (source.compare("all", Qt::CaseInsensitive) == 0 || source.compare("device", Qt::CaseInsensitive) == 0) {
        appWindow->deviceLog.clear();
    }
    return ok({{"cleared", source.toStdString()}});
}

nlohmann::json AgentAPI::handleStateGet(const nlohmann::json &params)
{
    bool includeTraceData = params.value("include_trace_data", false);
    auto &pref = Preferences::getInstance();
    bool prevSaveTraceData = pref.Debug.saveTraceData;
    if (includeTraceData) {
        pref.Debug.saveTraceData = true;
    }
    nlohmann::json setup = appWindow->SaveSetup();
    pref.Debug.saveTraceData = prevSaveTraceData;
    return ok(setup);
}

nlohmann::json AgentAPI::handleStateSet(const nlohmann::json &params)
{
    const nlohmann::json &setup = params.contains("setup") ? params["setup"] : params;
    if (!setup.is_object()) {
        return err("invalid_params", "Expected setup JSON object");
    }
    appWindow->LoadSetup(setup);
    return ok({{"loaded", true}});
}

nlohmann::json AgentAPI::handleStateSave(const nlohmann::json &params)
{
    if (!params.contains("path") || !params["path"].is_string()) {
        return err("invalid_params", "Missing string 'path'");
    }
    QString path = QString::fromStdString(params["path"].get<std::string>());
    QFileInfo fi(path);
    if (!fi.dir().exists()) {
        fi.dir().mkpath(".");
    }
    appWindow->SaveSetup(path);
    if (!path.endsWith(".setup")) {
        path.append(".setup");
    }
    return ok({{"path", QFileInfo(path).absoluteFilePath().toStdString()}});
}

nlohmann::json AgentAPI::handleStateLoad(const nlohmann::json &params)
{
    if (!params.contains("path") || !params["path"].is_string()) {
        return err("invalid_params", "Missing string 'path'");
    }
    QString path = QString::fromStdString(params["path"].get<std::string>());
    bool loaded = appWindow->LoadSetup(path);
    if (!loaded) {
        return err("load_failed", QString("Failed to load setup file: %1").arg(path));
    }
    return ok({{"loaded", true}, {"path", QFileInfo(path).absoluteFilePath().toStdString()}});
}

nlohmann::json AgentAPI::handleStateReset(const nlohmann::json &)
{
    appWindow->SetResetState();
    return ok({{"reset", true}});
}

nlohmann::json AgentAPI::handleDeviceList(const nlohmann::json &)
{
    appWindow->UpdateDeviceList();
    nlohmann::json arr = nlohmann::json::array();
    for (const auto &entry : appWindow->deviceList) {
        arr.push_back({
            {"serial", entry.serial.toStdString()},
            {"driver", entry.driver ? entry.driver->getDriverName().toStdString() : ""},
        });
    }
    return ok({
        {"devices", arr},
        {"connected", appWindow->getDevice() ? nlohmann::json(appWindow->getDevice()->getSerial().toStdString()) : nlohmann::json(nullptr)},
    });
}

nlohmann::json AgentAPI::handleDeviceConnect(const nlohmann::json &params)
{
    QString serial = params.contains("serial") && params["serial"].is_string()
        ? QString::fromStdString(params["serial"].get<std::string>())
        : QString();
    appWindow->UpdateDeviceList();
    bool connected = appWindow->ConnectToDevice(serial);
    if (!connected) {
        return err("connect_failed", serial.isEmpty() ? "No device available to connect" : QString("Failed to connect to device %1").arg(serial));
    }
    return ok({
        {"connected", true},
        {"serial", appWindow->getDevice() ? appWindow->getDevice()->getSerial().toStdString() : ""},
    });
}

nlohmann::json AgentAPI::handleDeviceDisconnect(const nlohmann::json &)
{
    appWindow->DisconnectDevice();
    return ok({{"connected", false}});
}

nlohmann::json AgentAPI::handleModesList(const nlohmann::json &)
{
    auto *mh = appWindow->getModeHandler();
    auto *active = mh ? mh->getActiveMode() : nullptr;
    nlohmann::json arr = nlohmann::json::array();
    if (mh) {
        auto modes = mh->getModes();
        for (size_t i = 0; i < modes.size(); ++i) {
            arr.push_back({
                {"index", i},
                {"name", modes[i]->getName().toStdString()},
                {"type", Mode::TypeToName(modes[i]->getType()).toStdString()},
                {"active", modes[i] == active},
            });
        }
    }
    return ok({{"modes", arr}});
}

nlohmann::json AgentAPI::handleModesActivate(const nlohmann::json &params)
{
    auto *mh = appWindow->getModeHandler();
    if (!mh) return err("internal_error", "No ModeHandler available");
    auto *mode = resolveMode(params);
    if (!mode) {
        return err("not_found", "Requested mode not found");
    }
    int idx = mh->findIndex(mode);
    if (idx < 0) {
        return err("not_found", "Mode index not found");
    }
    mh->setCurrentIndex(idx);
    return ok({
        {"index", idx},
        {"name", mode->getName().toStdString()},
        {"type", Mode::TypeToName(mode->getType()).toStdString()},
    });
}

nlohmann::json AgentAPI::handleModesPreset(const nlohmann::json &params)
{
    auto *mode = resolveMode(params);
    if (!mode) return err("not_found", "No active mode");
    mode->preset();
    return ok({{"preset", true}, {"mode", mode->getName().toStdString()}});
}

nlohmann::json AgentAPI::handlePreferencesGet(const nlohmann::json &params)
{
    auto &pref = Preferences::getInstance();
    if (params.contains("key") && params["key"].is_string()) {
        QString key = QString::fromStdString(params["key"].get<std::string>());
        QVariant val = pref.get(key);
        if (!val.isValid()) {
            return err("not_found", QString("Unknown preference key: %1").arg(key));
        }
        return ok({{"key", key.toStdString()}, {"value", qVariantToJson(val)}});
    }
    return ok(pref.toJSON());
}

nlohmann::json AgentAPI::handlePreferencesSet(const nlohmann::json &params)
{
    auto &pref = Preferences::getInstance();
    bool apply = params.value("apply", true);
    if (params.contains("values") && params["values"].is_object()) {
        for (auto it = params["values"].begin(); it != params["values"].end(); ++it) {
            QString key = QString::fromStdString(it.key());
            if (!pref.set(key, jsonToQVariant(it.value()))) {
                return err("invalid_key", QString("Failed to set preference key: %1").arg(key));
            }
        }
    } else if (params.contains("key") && params["key"].is_string() && params.contains("value")) {
        QString key = QString::fromStdString(params["key"].get<std::string>());
        if (!pref.set(key, jsonToQVariant(params["value"]))) {
            return err("invalid_key", QString("Failed to set preference key: %1").arg(key));
        }
    } else {
        return err("invalid_params", "Provide either 'key'+'value' or 'values' object");
    }
    if (apply) {
        appWindow->preferencesChanged();
    }
    return ok({{"updated", true}});
}

nlohmann::json AgentAPI::handleVnaGet(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");

    const auto &s = vna->settings;
    nlohmann::json excited = nlohmann::json::array();
    for (int p : s.excitedPorts) excited.push_back(p);

    return ok({
        {"sweep_type", VNA::SweepTypeToString(s.sweepType).toStdString()},
        {"start", s.Freq.start},
        {"stop", s.Freq.stop},
        {"center", (s.Freq.start + s.Freq.stop) / 2.0},
        {"span", s.Freq.stop - s.Freq.start},
        {"power", s.Freq.excitation_power},
        {"log_sweep", s.Freq.logSweep},
        {"power_start", s.Power.start},
        {"power_stop", s.Power.stop},
        {"power_freq", s.Power.frequency},
        {"points", s.npoints},
        {"ifbw", s.bandwidth},
        {"dwell_time", s.dwellTime},
        {"averaging", vna->averages},
        {"avg_level", vna->average.getLevel()},
        {"finished", vna->average.settled()},
        {"running", vna->running},
        {"single", vna->singleSweep},
        {"zerospan", s.zerospan},
        {"segments", s.segments},
        {"excited_ports", excited},
        {"limits_passing", vna->tiles ? vna->tiles->allLimitsPassing() : true},
        {"deembedding_active", vna->deembedding_active},
    });
}

nlohmann::json AgentAPI::handleVnaSet(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");

    if (params.contains("sweep_type") && params["sweep_type"].is_string()) {
        QString st = QString::fromStdString(params["sweep_type"].get<std::string>());
        if (st.compare("Power", Qt::CaseInsensitive) == 0) {
            vna->SetSweepType(VNA::SweepType::Power);
        } else if (st.compare("Frequency", Qt::CaseInsensitive) == 0) {
            vna->SetSweepType(VNA::SweepType::Frequency);
        } else {
            return err("invalid_params", "sweep_type must be 'Frequency' or 'Power'");
        }
    }
    if (params.value("full_span", false)) vna->SetFullSpan();
    if (params.value("zero_span", false)) vna->SetZeroSpan();
    if (params.value("match_cal", false)) vna->SpanMatchCal();

    if (params.contains("start") && params["start"].is_number()) vna->SetStartFreq(params["start"].get<double>());
    if (params.contains("stop") && params["stop"].is_number()) vna->SetStopFreq(params["stop"].get<double>());
    if (params.contains("center") && params["center"].is_number()) vna->SetCenterFreq(params["center"].get<double>());
    if (params.contains("span") && params["span"].is_number()) vna->SetSpan(params["span"].get<double>());
    if (params.contains("log_sweep") && params["log_sweep"].is_boolean()) vna->SetLogSweep(params["log_sweep"].get<bool>());
    if (params.contains("power") && params["power"].is_number()) vna->SetSourceLevel(params["power"].get<double>());
    if (params.contains("power_start") && params["power_start"].is_number()) vna->SetStartPower(params["power_start"].get<double>());
    if (params.contains("power_stop") && params["power_stop"].is_number()) vna->SetStopPower(params["power_stop"].get<double>());
    if (params.contains("power_freq") && params["power_freq"].is_number()) vna->SetPowerSweepFrequency(params["power_freq"].get<double>());
    if (params.contains("points") && params["points"].is_number_unsigned()) vna->SetPoints(params["points"].get<unsigned int>());
    if (params.contains("ifbw") && params["ifbw"].is_number()) vna->SetIFBandwidth(params["ifbw"].get<double>());
    if (params.contains("dwell_time") && params["dwell_time"].is_number()) vna->SetDwellTime(params["dwell_time"].get<double>());
    if (params.contains("averaging") && params["averaging"].is_number_unsigned()) vna->SetAveraging(params["averaging"].get<unsigned int>());
    if (params.contains("single") && params["single"].is_boolean()) vna->SetSingleSweep(params["single"].get<bool>());
    if (params.contains("running") && params["running"].is_boolean()) {
        if (params["running"].get<bool>()) vna->Run();
        else vna->Stop();
    }

    return handleVnaGet(params);
}

nlohmann::json AgentAPI::handleTracesList(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto traces = tm->getTraces();
    nlohmann::json arr = nlohmann::json::array();
    for (size_t i = 0; i < traces.size(); ++i) {
        arr.push_back(serializeTrace(traces[i], static_cast<int>(i)));
    }
    return ok({{"traces", arr}, {"count", arr.size()}});
}

nlohmann::json AgentAPI::handleTracesGet(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");
    auto res = serializeTrace(t, tm->findIndex(t));
    if (params.value("include_data", false)) {
        auto dataResp = handleTracesData(params);
        if (dataResp.value("ok", false)) {
            res["data"] = dataResp["result"];
        }
    }
    return ok(res);
}

nlohmann::json AgentAPI::handleTracesData(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");

    bool stepResp = params.value("step_response", false);
    bool hasStart = params.contains("start") && params["start"].is_number();
    bool hasStop = params.contains("stop") && params["stop"].is_number();
    double startX = hasStart ? params["start"].get<double>() : std::numeric_limits<double>::lowest();
    double stopX = hasStop ? params["stop"].get<double>() : std::numeric_limits<double>::max();
    int maxPoints = params.value("max_points", 0);

    std::vector<unsigned int> indices;
    const unsigned int n = t->size();
    indices.reserve(n);
    for (unsigned int i = 0; i < n; ++i) {
        auto s = t->sample(i, stepResp);
        if (s.x >= startX && s.x <= stopX) {
            indices.push_back(i);
        }
    }

    size_t stride = 1;
    if (maxPoints > 0 && indices.size() > static_cast<size_t>(maxPoints)) {
        stride = (indices.size() + maxPoints - 1) / maxPoints;
    }

    nlohmann::json pts = nlohmann::json::array();
    for (size_t k = 0; k < indices.size(); k += stride) {
        auto s = t->sample(indices[k], stepResp);
        double mag = std::abs(s.y);
        double db = Util::SparamTodB(s.y);
        double phaseDeg = std::arg(s.y) * 180.0 / M_PI;
        pts.push_back({
            {"x", safeDouble(s.x)},
            {"real", safeDouble(s.y.real())},
            {"imag", safeDouble(s.y.imag())},
            {"mag", safeDouble(mag)},
            {"db", safeDouble(db)},
            {"phase_deg", safeDouble(phaseDeg)},
        });
    }

    return ok({
        {"name", t->name().toStdString()},
        {"domain", TraceMath::dataTypeToString(t->outputType()).toStdString()},
        {"step_response", stepResp},
        {"total_samples", n},
        {"returned_samples", pts.size()},
        {"points", pts},
    });
}

nlohmann::json AgentAPI::handleTracesCreate(const nlohmann::json &params)
{
    auto *mode = resolveMode(params);
    auto *tm = traceModelForMode(mode);
    if (!tm) return err("not_found", "Active mode has no trace model");

    QString name = QString::fromStdString(params.value("name", std::string("Trace")));
    QString param = QString::fromStdString(params.value("parameter", mode->getType() == Mode::Type::SA ? std::string("PORT1") : std::string("S11")));
    QColor color = params.contains("color") && params["color"].is_string()
        ? QColor(QString::fromStdString(params["color"].get<std::string>()))
        : QColor::fromHsl((static_cast<int>(tm->getTraces().size()) * 55) % 360, 230, 140);

    auto *t = new Trace(name, color, param);
    QString src = QString::fromStdString(params.value("source", std::string("live"))).toLower();
    if (src == "live") {
        auto lt = Trace::TypeFromString(QString::fromStdString(params.value("live_type", std::string("Overwrite"))));
        if (lt == Trace::LivedataType::Invalid) lt = Trace::LivedataType::Overwrite;
        t->fromLivedata(lt, param);
    } else if (src == "math") {
        t->fromMath();
    } else {
        delete t;
        return err("invalid_params", "source must be 'live' or 'math' (use traces.import for files)");
    }

    if (params.contains("visible") && params["visible"].is_boolean()) t->setVisible(params["visible"].get<bool>());
    if (params.contains("velocity_factor") && params["velocity_factor"].is_number()) t->setVelocityFactor(params["velocity_factor"].get<double>());
    if (params.contains("reference_impedance") && params["reference_impedance"].is_number()) t->setReferenceImpedance(params["reference_impedance"].get<double>());
    if (params.contains("reflection") && params["reflection"].is_boolean()) t->setReflection(params["reflection"].get<bool>());

    tm->addTrace(t);

    if (src == "math") {
        if (params.contains("sources") && params["sources"].is_array()) {
            for (const auto &sObj : params["sources"]) {
                if (!sObj.is_object()) continue;
                auto *srcTrace = findTrace(tm, sObj, "trace", "trace_index");
                QString var = QString::fromStdString(sObj.value("variable", std::string("a")));
                if (srcTrace) {
                    t->addMathSource(srcTrace, var);
                }
            }
        }
        if (params.contains("formula") && params["formula"].is_string()) {
            t->setMathFormula(QString::fromStdString(params["formula"].get<std::string>()));
        }
    }

    return ok(serializeTrace(t, tm->findIndex(t)));
}

nlohmann::json AgentAPI::handleTracesUpdate(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");

    if (params.contains("new_name") && params["new_name"].is_string()) {
        t->setName(QString::fromStdString(params["new_name"].get<std::string>()));
    }
    if (params.contains("color") && params["color"].is_string()) {
        t->setColor(QColor(QString::fromStdString(params["color"].get<std::string>())));
    }
    if (params.contains("visible") && params["visible"].is_boolean()) {
        t->setVisible(params["visible"].get<bool>());
    }
    if (params.contains("paused") && params["paused"].is_boolean()) {
        if (params["paused"].get<bool>()) t->pause();
        else t->resume();
    }
    if (params.contains("velocity_factor") && params["velocity_factor"].is_number()) {
        t->setVelocityFactor(params["velocity_factor"].get<double>());
    }
    if (params.contains("reference_impedance") && params["reference_impedance"].is_number()) {
        t->setReferenceImpedance(params["reference_impedance"].get<double>());
    }
    if (params.contains("reflection") && params["reflection"].is_boolean()) {
        t->setReflection(params["reflection"].get<bool>());
    }
    if (params.contains("deembedding_active") && params["deembedding_active"].is_boolean()) {
        t->setDeembeddingActive(params["deembedding_active"].get<bool>());
    }
    if (params.contains("math_enabled") && params["math_enabled"].is_boolean()) {
        t->enableMath(params["math_enabled"].get<bool>());
    }
    if (params.contains("parameter") && params["parameter"].is_string()) {
        auto lt = t->liveType();
        if (params.contains("live_type") && params["live_type"].is_string()) {
            auto parsed = Trace::TypeFromString(QString::fromStdString(params["live_type"].get<std::string>()));
            if (parsed != Trace::LivedataType::Invalid) lt = parsed;
        }
        t->fromLivedata(lt, QString::fromStdString(params["parameter"].get<std::string>()));
    } else if (params.contains("live_type") && params["live_type"].is_string()) {
        auto parsed = Trace::TypeFromString(QString::fromStdString(params["live_type"].get<std::string>()));
        if (parsed != Trace::LivedataType::Invalid) {
            t->fromLivedata(parsed, t->liveParameter());
        }
    }
    if (params.contains("formula") && params["formula"].is_string()) {
        t->setMathFormula(QString::fromStdString(params["formula"].get<std::string>()));
    }
    return ok(serializeTrace(t, tm->findIndex(t)));
}

nlohmann::json AgentAPI::handleTracesDelete(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");
    QString deletedName = t->name();
    tm->removeTrace(t);
    return ok({{"deleted", deletedName.toStdString()}});
}

nlohmann::json AgentAPI::handleTracesImport(const nlohmann::json &params)
{
    auto *mode = resolveMode(params);
    auto *tm = traceModelForMode(mode);
    if (!tm) return err("not_found", "Active mode has no trace model");
    if (!params.contains("path") || !params["path"].is_string()) {
        return err("invalid_params", "Missing string 'path'");
    }

    QString path = QString::fromStdString(params["path"].get<std::string>());
    QFileInfo fi(path);
    if (!fi.exists()) {
        return err("not_found", QString("File not found: %1").arg(path));
    }

    QString prefix = params.contains("prefix") && params["prefix"].is_string()
        ? QString::fromStdString(params["prefix"].get<std::string>())
        : fi.completeBaseName() + "_";
    bool addToGraphs = params.value("add_to_graphs", true);
    bool applyCal = params.value("apply_cal", false);
    bool applyDeembed = params.value("apply_deembedding", false);

    std::vector<Trace *> traces;
    int touchstonePorts = 0;
    try {
        if (path.endsWith(".csv", Qt::CaseInsensitive)) {
            auto csv = CSV::fromFile(path);
            traces = Trace::createFromCSV(csv);
        } else {
            auto ts = Touchstone::fromFile(path.toStdString());
            traces = Trace::createFromTouchstone(ts);
            touchstonePorts = static_cast<int>(ts.ports());
        }
    } catch (const std::exception &e) {
        return err("import_failed", QString("Failed to import %1: %2").arg(path, e.what()));
    }

    std::vector<GraphEntry> graphs;
    if (addToGraphs) {
        collectGraphs(tilesForMode(mode), "0", graphs);
    }

    nlohmann::json imported = nlohmann::json::array();
    int baseCount = static_cast<int>(tm->getTraces().size());
    for (size_t i = 0; i < traces.size(); ++i) {
        auto *t = traces[i];
        t->setName(prefix + t->name());
        t->setColor(QColor::fromHsl(((baseCount + static_cast<int>(i)) * 65) % 360, 230, 140));
        tm->addTrace(t);
        if (addToGraphs) {
            bool addedSmith = false;
            bool addedXY = false;
            for (const auto &g : graphs) {
                if (!g.plot || !g.plot->supported(t)) continue;
                auto gtype = g.plot->getType();
                if (t->isReflection()) {
                    if (gtype == TracePlot::Type::SmithChart && !addedSmith) {
                        g.plot->enableTrace(t, true);
                        addedSmith = true;
                    } else if (gtype == TracePlot::Type::XYPlot && !addedXY) {
                        g.plot->enableTrace(t, true);
                        addedXY = true;
                    }
                } else {
                    if (gtype == TracePlot::Type::XYPlot && !addedXY) {
                        g.plot->enableTrace(t, true);
                        addedXY = true;
                    }
                }
            }
        }
        imported.push_back(serializeTrace(t, tm->findIndex(t)));
    }

    if ((applyCal || applyDeembed) && touchstonePorts > 0 && static_cast<int>(traces.size()) == touchstonePorts * touchstonePorts) {
        if (auto *vna = resolveVNA(params)) {
            std::map<QString, Trace *> set;
            for (int r = 1; r <= touchstonePorts; ++r) {
                for (int c = 1; c <= touchstonePorts; ++c) {
                    QString sname = "S" + QString::number(r) + QString::number(c);
                    set[sname] = traces[(r - 1) * touchstonePorts + (c - 1)];
                }
            }
            if (applyCal) vna->cal.correctTraces(set);
            if (applyDeembed) vna->deembedding.Deembed(set);
        }
    }

    return ok({{"imported", imported}, {"count", imported.size()}});
}

nlohmann::json AgentAPI::handleTracesExport(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");

    QString format = QString::fromStdString(params.value("format", std::string("touchstone"))).toLower();
    QString path = params.contains("path") && params["path"].is_string()
        ? QString::fromStdString(params["path"].get<std::string>())
        : QString();

    std::vector<Trace *> selected;
    if (params.contains("traces") && params["traces"].is_array()) {
        for (const auto &item : params["traces"]) {
            nlohmann::json lookup;
            if (item.is_string()) lookup["name"] = item;
            else if (item.is_number_integer()) lookup["index"] = item;
            auto *t = findTrace(tm, lookup);
            if (!t) {
                return err("not_found", "One of the requested traces for export was not found");
            }
            selected.push_back(t);
        }
    } else {
        selected = tm->getTraces();
    }

    if (selected.empty()) {
        return err("invalid_params", "No traces selected for export");
    }

    if (format == "csv") {
        if (path.isEmpty()) {
            return err("invalid_params", "CSV export requires 'path'");
        }
        CSV csv;
        unsigned int n = selected[0]->size();
        std::vector<double> xs;
        xs.reserve(n);
        for (unsigned int i = 0; i < n; ++i) {
            xs.push_back(selected[0]->sample(i).x);
        }
        csv.addColumn("Frequency", xs);
        for (auto *t : selected) {
            std::vector<double> reals, imags, dbs;
            reals.reserve(n);
            imags.reserve(n);
            dbs.reserve(n);
            for (unsigned int i = 0; i < n && i < t->size(); ++i) {
                auto y = t->sample(i).y;
                reals.push_back(y.real());
                imags.push_back(y.imag());
                dbs.push_back(Util::SparamTodB(y));
            }
            csv.addColumn(t->name() + "_real", reals);
            csv.addColumn(t->name() + "_imag", imags);
            csv.addColumn(t->name() + "_dB", dbs);
        }
        QFileInfo fi(path);
        if (!fi.dir().exists()) fi.dir().mkpath(".");
        csv.toFile(path);
        return ok({{"format", "csv"}, {"path", fi.absoluteFilePath().toStdString()}, {"points", n}});
    }

    int numTraces = static_cast<int>(selected.size());
    int ports = static_cast<int>(std::round(std::sqrt(numTraces)));
    if (ports * ports != numTraces) {
        return err("invalid_params", "Touchstone export requires a square number of traces (1 for .s1p, 4 for .s2p)");
    }

    unsigned int npoints = selected[0]->size();
    for (auto *t : selected) {
        if (t->outputType() != Trace::DataType::Frequency) {
            return err("invalid_params", QString("Trace %1 is not in frequency domain").arg(t->name()));
        }
        if (t->size() != npoints) {
            return err("invalid_params", "All traces in a Touchstone export must have the same number of samples");
        }
    }

    Touchstone ts(ports);
    ts.setReferenceImpedance(selected[0]->getReferenceImpedance());
    for (unsigned int i = 0; i < npoints; ++i) {
        Touchstone::Datapoint d;
        d.frequency = selected[0]->sample(i).x;
        for (auto *t : selected) {
            d.S.push_back(t->sample(i).y);
        }
        ts.AddDatapoint(d);
    }

    Touchstone::Scale scale = Touchstone::Scale::GHz;
    QString scaleStr = QString::fromStdString(params.value("scale", std::string("GHz"))).toLower();
    if (scaleStr == "hz") scale = Touchstone::Scale::Hz;
    else if (scaleStr == "khz") scale = Touchstone::Scale::kHz;
    else if (scaleStr == "mhz") scale = Touchstone::Scale::MHz;

    Touchstone::Format tsFmt = Touchstone::Format::RealImaginary;
    QString fmtStr = QString::fromStdString(params.value("ts_format", std::string("RI"))).toUpper();
    if (fmtStr == "DB") tsFmt = Touchstone::Format::DBAngle;
    else if (fmtStr == "MA") tsFmt = Touchstone::Format::MagnitudeAngle;

    if (!path.isEmpty()) {
        QFileInfo fi(path);
        if (!fi.dir().exists()) fi.dir().mkpath(".");
        ts.toFile(path, scale, tsFmt);
        return ok({
            {"format", "touchstone"},
            {"ports", ports},
            {"points", npoints},
            {"path", fi.absoluteFilePath().toStdString()},
        });
    }

    auto ss = ts.toString(scale, tsFmt);
    return ok({
        {"format", "touchstone"},
        {"ports", ports},
        {"points", npoints},
        {"content", ss.str()},
    });
}

nlohmann::json AgentAPI::handleMathList(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params, "trace", "trace_index");
    if (!t) t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");

    nlohmann::json arr = nlohmann::json::array();
    const auto &ops = t->getMathOperations();
    for (size_t i = 0; i < ops.size(); ++i) {
        auto *op = ops[i].math;
        if (op->getType() == TraceMath::Type::Last) continue;
        arr.push_back({
            {"index", i},
            {"type", mathTypeName(op->getType()).toStdString()},
            {"description", op->description().toStdString()},
            {"enabled", ops[i].enabled},
            {"status", mathStatusName(op->getStatus()).toStdString()},
            {"status_description", op->getStatus() == TraceMath::Status::Ok ? std::string("") : op->getStatusDescription().toStdString()},
            {"settings", op->toJSON()},
        });
    }
    return ok({{"trace", t->name().toStdString()}, {"math_enabled", t->mathEnabled()}, {"operations", arr}});
}

nlohmann::json AgentAPI::handleMathAdd(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params, "trace", "trace_index");
    if (!t) t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");
    if (!params.contains("type") || !params["type"].is_string()) {
        return err("invalid_params", "Missing string 'type' (TDR, DFT, TimeGate, MedianFilter, Expression, TimeDomainGating)");
    }

    auto type = parseMathType(QString::fromStdString(params["type"].get<std::string>()));
    if (type == TraceMath::Type::Last) {
        return err("invalid_params", "Unknown math operation type");
    }

    auto ops = TraceMath::createMath(type);
    if (ops.empty()) {
        return err("internal_error", "Failed to create math operation");
    }
    if (params.contains("settings") && params["settings"].is_object() && ops.size() == 1) {
        ops[0]->fromJSON(params["settings"]);
    }
    t->addMathOperations(ops);
    return handleMathList(params);
}

nlohmann::json AgentAPI::handleMathUpdate(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params, "trace", "trace_index");
    if (!t) t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");
    if (!params.contains("index") || !params["index"].is_number_unsigned()) {
        return err("invalid_params", "Missing unsigned integer 'index' (>= 1)");
    }

    unsigned int idx = params["index"].get<unsigned int>();
    const auto &ops = t->getMathOperations();
    if (idx < 1 || idx >= ops.size()) {
        return err("out_of_range", QString("Math index %1 out of range (valid: 1..%2)").arg(idx).arg(ops.size() > 0 ? ops.size() - 1 : 0));
    }

    if (params.contains("settings") && params["settings"].is_object()) {
        auto merged = ops[idx].math->toJSON();
        for (auto it = params["settings"].begin(); it != params["settings"].end(); ++it) {
            merged[it.key()] = it.value();
        }
        ops[idx].math->fromJSON(merged);
    }
    if (params.contains("enabled") && params["enabled"].is_boolean()) {
        t->enableMathOperation(idx, params["enabled"].get<bool>());
    }
    return handleMathList(params);
}

nlohmann::json AgentAPI::handleMathRemove(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params, "trace", "trace_index");
    if (!t) t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");
    if (!params.contains("index") || !params["index"].is_number_unsigned()) {
        return err("invalid_params", "Missing unsigned integer 'index' (>= 1)");
    }

    unsigned int idx = params["index"].get<unsigned int>();
    if (idx < 1 || idx >= t->getMathOperations().size()) {
        return err("out_of_range", "Math index out of range");
    }
    t->removeMathOperation(idx);
    return handleMathList(params);
}

nlohmann::json AgentAPI::handleMathSwap(const nlohmann::json &params)
{
    auto *tm = traceModelForMode(resolveMode(params));
    if (!tm) return err("not_found", "Active mode has no trace model");
    auto *t = findTrace(tm, params, "trace", "trace_index");
    if (!t) t = findTrace(tm, params);
    if (!t) return err("not_found", "Trace not found");
    if (!params.contains("index") || !params["index"].is_number_unsigned()) {
        return err("invalid_params", "Missing unsigned integer 'index'");
    }
    t->swapMathOrder(params["index"].get<unsigned int>());
    return handleMathList(params);
}

nlohmann::json AgentAPI::handleMarkersList(const nlohmann::json &params)
{
    auto *mm = markerModelForMode(resolveMode(params));
    if (!mm) return err("not_found", "Active mode has no marker model");
    mm->updateMarkers();
    auto markers = mm->getMarkers();
    nlohmann::json arr = nlohmann::json::array();
    for (size_t i = 0; i < markers.size(); ++i) {
        arr.push_back(serializeMarker(markers[i], static_cast<int>(i)));
    }
    return ok({{"markers", arr}, {"count", arr.size()}});
}

nlohmann::json AgentAPI::handleMarkersCreate(const nlohmann::json &params)
{
    auto *mode = resolveMode(params);
    auto *tm = traceModelForMode(mode);
    auto *mm = markerModelForMode(mode);
    if (!tm || !mm) return err("not_found", "Active mode has no trace/marker model");

    Trace *t = findTrace(tm, params, "trace", "trace_index");
    if (!t) {
        auto traces = tm->getTraces();
        if (traces.empty()) {
            return err("not_found", "No traces available to attach marker");
        }
        t = traces[0];
    }

    auto *m = mm->createDefaultMarker();
    if (!m) {
        return err("internal_error", "Failed to create marker");
    }
    mm->addMarker(m);
    if (params.contains("number") && params["number"].is_number_integer()) {
        m->setNumber(params["number"].get<int>());
    }
    m->assignTrace(t);

    if (params.contains("type") && params["type"].is_string()) {
        auto mt = parseMarkerType(QString::fromStdString(params["type"].get<std::string>()));
        if (mt != Marker::Type::Last) {
            m->setType(mt);
        }
    }
    if (params.contains("restrict") && params["restrict"].is_boolean()) {
        m->restrictPosition = params["restrict"].get<bool>();
    }
    if (params.contains("min_position") && params["min_position"].is_number()) {
        m->minPosition = params["min_position"].get<double>();
    }
    if (params.contains("max_position") && params["max_position"].is_number()) {
        m->maxPosition = params["max_position"].get<double>();
    }
    if (params.contains("position") && params["position"].is_number()) {
        m->setPosition(params["position"].get<double>());
    } else {
        m->setToMiddleOfTrace();
    }
    if (params.contains("setting") && params["setting"].is_number()) {
        m->adjustSettings(params["setting"].get<double>());
    }
    if (params.contains("visible") && params["visible"].is_boolean()) {
        m->setVisible(params["visible"].get<bool>());
    }
    if (params.contains("group") && params["group"].is_number_unsigned()) {
        mm->addToGroupCreateIfNotExisting(m, params["group"].get<unsigned int>());
    }
    if (params.contains("delta_number") && params["delta_number"].is_number_integer()) {
        int dn = params["delta_number"].get<int>();
        for (auto *other : mm->getMarkers()) {
            if (other->getNumber() == dn) {
                m->assignDeltaMarker(other);
                break;
            }
        }
    }
    if (params.contains("table_format") && params["table_format"].is_string()) {
        auto f = Marker::formatFromString(QString::fromStdString(params["table_format"].get<std::string>()));
        if (f != Marker::Format::Last) m->setTableFormat(f);
    }
    if (params.contains("graph_formats") && params["graph_formats"].is_array()) {
        m->formatGraph.clear();
        for (const auto &fi : params["graph_formats"]) {
            if (!fi.is_string()) continue;
            auto f = Marker::formatFromString(QString::fromStdString(fi.get<std::string>()));
            if (f != Marker::Format::Last) m->formatGraph.insert(f);
        }
        m->constrainFormat();
    }

    m->update();
    auto markers = mm->getMarkers();
    int idx = static_cast<int>(markers.size()) - 1;
    for (size_t i = 0; i < markers.size(); ++i) {
        if (markers[i] == m) {
            idx = static_cast<int>(i);
            break;
        }
    }
    return ok(serializeMarker(m, idx));
}

nlohmann::json AgentAPI::handleMarkersUpdate(const nlohmann::json &params)
{
    auto *mode = resolveMode(params);
    auto *tm = traceModelForMode(mode);
    auto *mm = markerModelForMode(mode);
    if (!tm || !mm) return err("not_found", "Active mode has no trace/marker model");
    auto *m = findMarker(mm, params);
    if (!m) return err("not_found", "Marker not found");

    if (params.contains("trace") || params.contains("trace_index")) {
        auto *t = findTrace(tm, params, "trace", "trace_index");
        if (!t) return err("not_found", "Target trace not found");
        m->assignTrace(t);
    }
    if (params.contains("type") && params["type"].is_string()) {
        auto mt = parseMarkerType(QString::fromStdString(params["type"].get<std::string>()));
        if (mt == Marker::Type::Last) return err("invalid_params", "Unknown marker type");
        m->setType(mt);
    }
    if (params.contains("restrict") && params["restrict"].is_boolean()) {
        m->restrictPosition = params["restrict"].get<bool>();
    }
    if (params.contains("min_position") && params["min_position"].is_number()) {
        m->minPosition = params["min_position"].get<double>();
    }
    if (params.contains("max_position") && params["max_position"].is_number()) {
        m->maxPosition = params["max_position"].get<double>();
    }
    if (params.contains("position") && params["position"].is_number()) {
        m->setPosition(params["position"].get<double>());
    }
    if (params.contains("setting") && params["setting"].is_number()) {
        m->adjustSettings(params["setting"].get<double>());
    }
    if (params.contains("visible") && params["visible"].is_boolean()) {
        m->setVisible(params["visible"].get<bool>());
    }
    if (params.contains("group")) {
        if (params["group"].is_null()) {
            if (m->getGroup()) m->getGroup()->remove(m);
        } else if (params["group"].is_number_unsigned()) {
            mm->addToGroupCreateIfNotExisting(m, params["group"].get<unsigned int>());
        }
    }
    if (params.contains("delta_number") && params["delta_number"].is_number_integer()) {
        int dn = params["delta_number"].get<int>();
        for (auto *other : mm->getMarkers()) {
            if (other->getNumber() == dn) {
                m->assignDeltaMarker(other);
                break;
            }
        }
    }
    if (params.contains("table_format") && params["table_format"].is_string()) {
        auto f = Marker::formatFromString(QString::fromStdString(params["table_format"].get<std::string>()));
        if (f != Marker::Format::Last) m->setTableFormat(f);
    }
    if (params.contains("graph_formats") && params["graph_formats"].is_array()) {
        m->formatGraph.clear();
        for (const auto &fi : params["graph_formats"]) {
            if (!fi.is_string()) continue;
            auto f = Marker::formatFromString(QString::fromStdString(fi.get<std::string>()));
            if (f != Marker::Format::Last) m->formatGraph.insert(f);
        }
        m->constrainFormat();
    }

    m->update();
    auto markers = mm->getMarkers();
    int idx = 0;
    for (size_t i = 0; i < markers.size(); ++i) {
        if (markers[i] == m) {
            idx = static_cast<int>(i);
            break;
        }
    }
    return ok(serializeMarker(m, idx));
}

nlohmann::json AgentAPI::handleMarkersDelete(const nlohmann::json &params)
{
    auto *mm = markerModelForMode(resolveMode(params));
    if (!mm) return err("not_found", "Active mode has no marker model");
    auto *m = findMarker(mm, params);
    if (!m) return err("not_found", "Marker not found");
    int num = m->getNumber();
    delete m;
    return ok({{"deleted_number", num}});
}

nlohmann::json AgentAPI::handleMarkersClear(const nlohmann::json &params)
{
    auto *mm = markerModelForMode(resolveMode(params));
    if (!mm) return err("not_found", "Active mode has no marker model");
    auto markers = mm->getMarkers();
    int count = static_cast<int>(markers.size());
    for (auto *m : markers) {
        delete m;
    }
    return ok({{"deleted_count", count}});
}

nlohmann::json AgentAPI::handleGraphsList(const nlohmann::json &params)
{
    auto *tiles = tilesForMode(resolveMode(params));
    if (!tiles) return err("not_found", "Active mode has no graphs");
    std::vector<GraphEntry> graphs;
    collectGraphs(tiles, "0", graphs);
    nlohmann::json arr = nlohmann::json::array();
    for (const auto &g : graphs) {
        arr.push_back(serializeGraph(g));
    }
    return ok({{"graphs", arr}, {"count", arr.size()}});
}

nlohmann::json AgentAPI::handleGraphsGet(const nlohmann::json &params)
{
    auto *tiles = tilesForMode(resolveMode(params));
    if (!tiles) return err("not_found", "Active mode has no graphs");
    if (!params.contains("index") || !params["index"].is_number_integer()) {
        return err("invalid_params", "Missing integer 'index'");
    }
    std::vector<GraphEntry> graphs;
    collectGraphs(tiles, "0", graphs);
    int idx = params["index"].get<int>();
    if (idx < 0 || idx >= static_cast<int>(graphs.size())) {
        return err("out_of_range", "Graph index out of range");
    }
    return ok(serializeGraph(graphs[idx]));
}

nlohmann::json AgentAPI::handleGraphsSet(const nlohmann::json &params)
{
    auto *tiles = tilesForMode(resolveMode(params));
    if (!tiles) return err("not_found", "Active mode has no graphs");
    if (!params.contains("index") || !params["index"].is_number_integer() ||
        !params.contains("settings") || !params["settings"].is_object()) {
        return err("invalid_params", "Expected integer 'index' and object 'settings'");
    }
    std::vector<GraphEntry> graphs;
    collectGraphs(tiles, "0", graphs);
    int idx = params["index"].get<int>();
    if (idx < 0 || idx >= static_cast<int>(graphs.size())) {
        return err("out_of_range", "Graph index out of range");
    }
    auto merged = graphs[idx].plot->toJSON();
    for (auto it = params["settings"].begin(); it != params["settings"].end(); ++it) {
        merged[it.key()] = it.value();
    }
    graphs[idx].plot->fromJSON(merged);
    return ok(serializeGraph(graphs[idx]));
}

nlohmann::json AgentAPI::handleGraphsSetTrace(const nlohmann::json &params)
{
    auto *mode = resolveMode(params);
    auto *tiles = tilesForMode(mode);
    auto *tm = traceModelForMode(mode);
    if (!tiles || !tm) return err("not_found", "Active mode has no graphs/traces");
    if (!params.contains("index") || !params["index"].is_number_integer() ||
        !params.contains("enabled") || !params["enabled"].is_boolean()) {
        return err("invalid_params", "Expected integer 'index', 'trace', and boolean 'enabled'");
    }
    auto *t = findTrace(tm, params, "trace", "trace_index");
    if (!t) return err("not_found", "Trace not found");

    std::vector<GraphEntry> graphs;
    collectGraphs(tiles, "0", graphs);
    int idx = params["index"].get<int>();
    if (idx < 0 || idx >= static_cast<int>(graphs.size())) {
        return err("out_of_range", "Graph index out of range");
    }
    graphs[idx].plot->enableTrace(t, params["enabled"].get<bool>());
    return ok(serializeGraph(graphs[idx]));
}

nlohmann::json AgentAPI::handleGraphsLayoutGet(const nlohmann::json &params)
{
    auto *tiles = tilesForMode(resolveMode(params));
    if (!tiles) return err("not_found", "Active mode has no graphs");
    return ok(tiles->toJSON());
}

nlohmann::json AgentAPI::handleGraphsLayoutSet(const nlohmann::json &params)
{
    auto *tiles = tilesForMode(resolveMode(params));
    if (!tiles) return err("not_found", "Active mode has no graphs");
    const auto &layout = params.contains("layout") ? params["layout"] : params;
    if (!layout.is_object()) {
        return err("invalid_params", "Expected JSON object 'layout'");
    }
    tiles->fromJSON(layout);
    return handleGraphsList(params);
}

nlohmann::json AgentAPI::handleCalibrationStatus(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    return ok(serializeCalibration(vna));
}

nlohmann::json AgentAPI::handleCalibrationLoad(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    if (!params.contains("path") || !params["path"].is_string()) {
        return err("invalid_params", "Missing string 'path'");
    }
    QString path = QString::fromStdString(params["path"].get<std::string>());
    if (!vna->LoadCalibration(path)) {
        return err("load_failed", QString("Failed to load calibration: %1").arg(path));
    }
    if (params.value("match_span", false)) {
        vna->SpanMatchCal();
    }
    return ok(serializeCalibration(vna));
}

nlohmann::json AgentAPI::handleCalibrationSave(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    if (!params.contains("path") || !params["path"].is_string()) {
        return err("invalid_params", "Missing string 'path'");
    }
    QString path = QString::fromStdString(params["path"].get<std::string>());
    QFileInfo fi(path);
    if (!fi.dir().exists()) fi.dir().mkpath(".");
    if (!vna->SaveCalibration(path)) {
        return err("save_failed", QString("Failed to save calibration: %1").arg(path));
    }
    return ok({{"path", fi.absoluteFilePath().toStdString()}});
}

nlohmann::json AgentAPI::handleCalibrationActivate(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    if (!params.contains("type") || !params["type"].is_string()) {
        return err("invalid_params", "Missing string 'type' (e.g. OSL_1, SOLT_12)");
    }
    auto ct = Calibration::CalType::fromShortString(QString::fromStdString(params["type"].get<std::string>()));
    if (ct.type == Calibration::Type::None) {
        return err("invalid_params", "Invalid calibration type string");
    }
    if (!vna->cal.compute(ct)) {
        return err("compute_failed", "Insufficient calibration measurements to compute requested calibration");
    }
    return ok(serializeCalibration(vna));
}

nlohmann::json AgentAPI::handleCalibrationDeactivate(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    vna->DisableCalibration();
    return ok(serializeCalibration(vna));
}

nlohmann::json AgentAPI::handleCalibrationReset(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    vna->cal.reset();
    return ok(serializeCalibration(vna));
}

nlohmann::json AgentAPI::handleCalibrationMatchSpan(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    bool matched = vna->SpanMatchCal();
    return ok({{"matched", matched}, {"vna", handleVnaGet(params)["result"]}});
}

nlohmann::json AgentAPI::handleCalibrationImportErrorTerms(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    bool addToGraphs = params.value("add_to_graphs", false);
    auto traces = vna->cal.getErrorTermTraces();
    std::vector<GraphEntry> graphs;
    if (addToGraphs) collectGraphs(vna->tiles, "0", graphs);
    nlohmann::json arr = nlohmann::json::array();
    for (auto *t : traces) {
        vna->traceModel.addTrace(t);
        if (addToGraphs) {
            for (const auto &g : graphs) {
                if (g.plot && g.plot->supported(t)) g.plot->enableTrace(t, true);
            }
        }
        arr.push_back(serializeTrace(t, vna->traceModel.findIndex(t)));
    }
    return ok({{"imported", arr}, {"count", arr.size()}});
}

nlohmann::json AgentAPI::handleCalibrationImportMeasurements(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    bool addToGraphs = params.value("add_to_graphs", false);
    auto traces = vna->cal.getMeasurementTraces();
    std::vector<GraphEntry> graphs;
    if (addToGraphs) collectGraphs(vna->tiles, "0", graphs);
    nlohmann::json arr = nlohmann::json::array();
    for (auto *t : traces) {
        vna->traceModel.addTrace(t);
        if (addToGraphs) {
            for (const auto &g : graphs) {
                if (g.plot && g.plot->supported(t)) g.plot->enableTrace(t, true);
            }
        }
        arr.push_back(serializeTrace(t, vna->traceModel.findIndex(t)));
    }
    return ok({{"imported", arr}, {"count", arr.size()}});
}

nlohmann::json AgentAPI::handleCalibrationKitGet(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    return ok(vna->cal.getKit().toJSON());
}

nlohmann::json AgentAPI::handleCalibrationKitSet(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    const auto &kit = params.contains("kit") ? params["kit"] : params;
    if (!kit.is_object()) {
        return err("invalid_params", "Expected JSON object 'kit'");
    }
    vna->cal.getKit().fromJSON(kit);
    if (vna->cal.getCaltype().type != Calibration::Type::None) {
        vna->cal.compute(vna->cal.getCaltype());
    }
    return ok(vna->cal.getKit().toJSON());
}

nlohmann::json AgentAPI::handleDeembeddingGet(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    auto opts = vna->deembedding.toJSON();
    if (!opts.is_array()) {
        opts = nlohmann::json::array();
    }
    return ok({
        {"active", vna->deembedding_active},
        {"measuring", vna->deembedding.isMeasuring()},
        {"options", opts},
    });
}

nlohmann::json AgentAPI::handleDeembeddingSet(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    if (params.contains("options") && params["options"].is_array()) {
        vna->deembedding.fromJSON(params["options"]);
    }
    if (params.contains("active") && params["active"].is_boolean()) {
        vna->EnableDeembedding(params["active"].get<bool>());
    }
    return handleDeembeddingGet(params);
}

nlohmann::json AgentAPI::handleDeembeddingApplyToTraces(const nlohmann::json &params)
{
    auto *vna = resolveVNA(params);
    if (!vna) return err("not_found", "No VNA mode available");
    if (!params.contains("traces") || !params["traces"].is_object()) {
        return err("invalid_params", "Expected object 'traces' mapping S-parameters (e.g. {\"S11\": \"trace_name\"})");
    }
    std::map<QString, Trace *> traceSet;
    for (auto it = params["traces"].begin(); it != params["traces"].end(); ++it) {
        nlohmann::json lookup;
        if (it.value().is_string()) lookup["name"] = it.value();
        else if (it.value().is_number_integer()) lookup["index"] = it.value();
        auto *t = findTrace(&vna->traceModel, lookup);
        if (!t) {
            return err("not_found", QString("Trace for %1 not found").arg(QString::fromStdString(it.key())));
        }
        traceSet[QString::fromStdString(it.key())] = t;
    }
    if (traceSet.empty()) {
        return err("invalid_params", "Trace map is empty");
    }
    vna->deembedding.Deembed(traceSet);
    return ok({{"applied", true}, {"count", traceSet.size()}});
}

nlohmann::json AgentAPI::handleUiGet(const nlohmann::json &)
{
    nlohmann::json docks = nlohmann::json::array();
    for (auto *d : appWindow->findChildren<QDockWidget *>()) {
        docks.push_back({
            {"object_name", d->objectName().toStdString()},
            {"title", d->windowTitle().toStdString()},
            {"visible", d->isVisible()},
        });
    }
    nlohmann::json toolbars = nlohmann::json::array();
    for (auto *tb : appWindow->findChildren<QToolBar *>()) {
        toolbars.push_back({
            {"object_name", tb->objectName().toStdString()},
            {"title", tb->windowTitle().toStdString()},
            {"visible", tb->isVisible()},
        });
    }
    return ok({
        {"gui_enabled", AppWindow::showGUI()},
        {"visible", appWindow->isVisible()},
        {"title", appWindow->windowTitle().toStdString()},
        {"geometry", {
            {"x", appWindow->x()},
            {"y", appWindow->y()},
            {"width", appWindow->width()},
            {"height", appWindow->height()},
        }},
        {"docks", docks},
        {"toolbars", toolbars},
    });
}

nlohmann::json AgentAPI::handleUiSet(const nlohmann::json &params)
{
    if (params.contains("width") && params.contains("height") &&
        params["width"].is_number_integer() && params["height"].is_number_integer()) {
        appWindow->resize(params["width"].get<int>(), params["height"].get<int>());
    }
    if (params.contains("dock") && params["dock"].is_object()) {
        QString name = QString::fromStdString(params["dock"].value("name", std::string("")));
        bool vis = params["dock"].value("visible", true);
        for (auto *d : appWindow->findChildren<QDockWidget *>()) {
            if (d->windowTitle().compare(name, Qt::CaseInsensitive) == 0 ||
                d->objectName().compare(name, Qt::CaseInsensitive) == 0) {
                d->setVisible(vis);
            }
        }
    }
    if (params.value("raise", false)) {
        appWindow->show();
        appWindow->raise();
        appWindow->activateWindow();
    }
    return handleUiGet(params);
}
