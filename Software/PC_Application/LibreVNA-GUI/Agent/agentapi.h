#ifndef AGENTAPI_H
#define AGENTAPI_H

#include "json.hpp"

#include <QObject>
#include <QString>

class AppWindow;
class Mode;
class VNA;
class SpectrumAnalyzer;
class TraceModel;
class MarkerModel;
class TileWidget;
class TracePlot;
class Trace;
class Marker;

class AgentAPI : public QObject
{
    Q_OBJECT
public:
    explicit AgentAPI(AppWindow *window, QObject *parent = nullptr);

    nlohmann::json dispatch(const QString &method, const nlohmann::json &params);

private:
    static nlohmann::json ok(const nlohmann::json &result = nlohmann::json::object());
    static nlohmann::json err(const QString &code, const QString &message);
    static nlohmann::json safeDouble(double v);

    Mode *resolveMode(const nlohmann::json &params) const;
    VNA *resolveVNA(const nlohmann::json &params) const;
    TraceModel *traceModelForMode(Mode *mode) const;
    MarkerModel *markerModelForMode(Mode *mode) const;
    TileWidget *tilesForMode(Mode *mode) const;
    Trace *findTrace(TraceModel *model, const nlohmann::json &params, const char *nameKey = "name", const char *indexKey = "index") const;
    Marker *findMarker(MarkerModel *model, const nlohmann::json &params) const;

    struct GraphEntry {
        int index;
        QString path;
        TileWidget *tile;
        TracePlot *plot;
    };
    void collectGraphs(TileWidget *tile, const QString &path, std::vector<GraphEntry> &out) const;

    nlohmann::json serializeTrace(Trace *t, int index) const;
    nlohmann::json serializeMarker(Marker *m, int index) const;
    nlohmann::json serializeGraph(const GraphEntry &g) const;
    nlohmann::json serializeCalibration(VNA *vna) const;

    // Handlers
    nlohmann::json handlePing(const nlohmann::json &params);
    nlohmann::json handleHelp(const nlohmann::json &params);
    nlohmann::json handleInfo(const nlohmann::json &params);
    nlohmann::json handleQuit(const nlohmann::json &params);

    nlohmann::json handleScpiExec(const nlohmann::json &params);
    nlohmann::json handleScpiBatch(const nlohmann::json &params);
    nlohmann::json handleScpiList(const nlohmann::json &params);

    nlohmann::json handleScreenshot(const nlohmann::json &params);

    nlohmann::json handleLogsGet(const nlohmann::json &params);
    nlohmann::json handleLogsClear(const nlohmann::json &params);

    nlohmann::json handleStateGet(const nlohmann::json &params);
    nlohmann::json handleStateSet(const nlohmann::json &params);
    nlohmann::json handleStateSave(const nlohmann::json &params);
    nlohmann::json handleStateLoad(const nlohmann::json &params);
    nlohmann::json handleStateReset(const nlohmann::json &params);

    nlohmann::json handleDeviceList(const nlohmann::json &params);
    nlohmann::json handleDeviceConnect(const nlohmann::json &params);
    nlohmann::json handleDeviceDisconnect(const nlohmann::json &params);

    nlohmann::json handleModesList(const nlohmann::json &params);
    nlohmann::json handleModesActivate(const nlohmann::json &params);
    nlohmann::json handleModesPreset(const nlohmann::json &params);

    nlohmann::json handlePreferencesGet(const nlohmann::json &params);
    nlohmann::json handlePreferencesSet(const nlohmann::json &params);

    nlohmann::json handleVnaGet(const nlohmann::json &params);
    nlohmann::json handleVnaSet(const nlohmann::json &params);

    nlohmann::json handleTracesList(const nlohmann::json &params);
    nlohmann::json handleTracesGet(const nlohmann::json &params);
    nlohmann::json handleTracesData(const nlohmann::json &params);
    nlohmann::json handleTracesCreate(const nlohmann::json &params);
    nlohmann::json handleTracesUpdate(const nlohmann::json &params);
    nlohmann::json handleTracesDelete(const nlohmann::json &params);
    nlohmann::json handleTracesImport(const nlohmann::json &params);
    nlohmann::json handleTracesExport(const nlohmann::json &params);

    nlohmann::json handleMathList(const nlohmann::json &params);
    nlohmann::json handleMathAdd(const nlohmann::json &params);
    nlohmann::json handleMathUpdate(const nlohmann::json &params);
    nlohmann::json handleMathRemove(const nlohmann::json &params);
    nlohmann::json handleMathSwap(const nlohmann::json &params);

    nlohmann::json handleMarkersList(const nlohmann::json &params);
    nlohmann::json handleMarkersCreate(const nlohmann::json &params);
    nlohmann::json handleMarkersUpdate(const nlohmann::json &params);
    nlohmann::json handleMarkersDelete(const nlohmann::json &params);
    nlohmann::json handleMarkersClear(const nlohmann::json &params);

    nlohmann::json handleGraphsList(const nlohmann::json &params);
    nlohmann::json handleGraphsGet(const nlohmann::json &params);
    nlohmann::json handleGraphsSet(const nlohmann::json &params);
    nlohmann::json handleGraphsSetTrace(const nlohmann::json &params);
    nlohmann::json handleGraphsLayoutGet(const nlohmann::json &params);
    nlohmann::json handleGraphsLayoutSet(const nlohmann::json &params);

    nlohmann::json handleCalibrationStatus(const nlohmann::json &params);
    nlohmann::json handleCalibrationLoad(const nlohmann::json &params);
    nlohmann::json handleCalibrationSave(const nlohmann::json &params);
    nlohmann::json handleCalibrationActivate(const nlohmann::json &params);
    nlohmann::json handleCalibrationDeactivate(const nlohmann::json &params);
    nlohmann::json handleCalibrationReset(const nlohmann::json &params);
    nlohmann::json handleCalibrationMatchSpan(const nlohmann::json &params);
    nlohmann::json handleCalibrationImportErrorTerms(const nlohmann::json &params);
    nlohmann::json handleCalibrationImportMeasurements(const nlohmann::json &params);
    nlohmann::json handleCalibrationKitGet(const nlohmann::json &params);
    nlohmann::json handleCalibrationKitSet(const nlohmann::json &params);

    nlohmann::json handleDeembeddingGet(const nlohmann::json &params);
    nlohmann::json handleDeembeddingSet(const nlohmann::json &params);
    nlohmann::json handleDeembeddingApplyToTraces(const nlohmann::json &params);

    nlohmann::json handleUiGet(const nlohmann::json &params);
    nlohmann::json handleUiSet(const nlohmann::json &params);

    AppWindow *appWindow;
};

#endif // AGENTAPI_H
