/*
    Copyright (C) 2009 Andrew Caudwell (acaudwell@gmail.com)

    This program is free software; you can redistribute it and/or
    modify it under the terms of the GNU General Public License
    as published by the Free Software Foundation; either version
    3 of the License, or (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "gource.h"
#include <set>
#include <cmath>
#include <ctime>
#include <cstdio>
#include "core/png_writer.h"
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <algorithm>

bool  gGourceDrawBackground  = true;
bool  gGourceQuadTreeDebug   = false;
int   gGourceMaxQuadTreeDepth = 6;

int gGourceUserInnerLoops = 0;

Gource::Gource(FrameExporter* exporter) {

    this->logfile = gGourceSettings.path;
    commitlog = 0;

    //disable OpenGL 2.0 functions if not supported
    if(!GLEW_VERSION_2_0) gGourceSettings.ffp = true;

    if(!gGourceSettings.file_graphic) {
        gGourceSettings.file_graphic = texturemanager.grab("file.png", true, GL_CLAMP_TO_EDGE);
    }

    if(gGourceSettings.default_font_scale) {
        if(display.viewport_dpi_ratio.x > 1.0f) {
            gGourceSettings.font_scale = display.viewport_dpi_ratio.x;
        } else {
            int threshold = 1600;
            gGourceSettings.font_scale = (float) (1 + glm::max(0, display.height / threshold));
        }
        debugLog("setting font scale for resolution %d x %d to %.2f", display.width, display.height, gGourceSettings.font_scale);
        gGourceSettings.setScaledFontSizes();
    }

    fontlarge = fontmanager.grab(gGourceSettings.font_file, 42 * gGourceSettings.font_scale);
    fontlarge.dropShadow(true);
    fontlarge.roundCoordinates(true);

    fontmedium = fontmanager.grab(gGourceSettings.font_file, gGourceSettings.scaled_font_size);
    fontmedium.dropShadow(true);
    fontmedium.roundCoordinates(false);

    fontcaption = fontmanager.grab(gGourceSettings.font_file, gGourceSettings.caption_size);
    fontcaption.dropShadow(true);
    fontcaption.roundCoordinates(false);
    fontcaption.alignTop(false);

    font = fontmanager.grab(gGourceSettings.font_file, 14 * gGourceSettings.font_scale);
    font.dropShadow(true);
    font.roundCoordinates(true);

    fontdirname = fontmanager.grab(gGourceSettings.font_file, gGourceSettings.scaled_dirname_font_size);
    fontdirname.dropShadow(true);
    fontdirname.roundCoordinates(true);

    slider.init();

    //only use bloom with alpha channel if transparent due to artifacts on some video cards
    std::string bloom_tga = gGourceSettings.transparent ? "bloom_alpha.tga" : "bloom.tga";

    bloomtex = texturemanager.grab(bloom_tga);
    beamtex  = texturemanager.grab("beam.png");
    usertex  = texturemanager.grab("user.png", true, GL_CLAMP_TO_EDGE);

    shadow_shader = text_shader = bloom_shader = 0;

    if(!gGourceSettings.ffp) {
        shadow_shader      = shadermanager.grab("shadow");
        bloom_shader       = shadermanager.grab("bloom");
        text_shader        = shadermanager.grab("text");
    }

    //calculate once
    GLint max_texture_size;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
    font_texel_size = 1.0f / (float) std::min( 512, max_texture_size );

    logotex = 0;
    backgroundtex = 0;

    //load logo
    if(gGourceSettings.logo.size() > 0) {
        bool mipmap_logo = !(GLEW_ARB_texture_non_power_of_two || GLEW_VERSION_2_0);
        logotex = texturemanager.grabFile(gGourceSettings.logo, mipmap_logo);
    }

    //load background image
    if(gGourceSettings.background_image.size() > 0) {
        backgroundtex = texturemanager.grabFile(gGourceSettings.background_image);
    }

    stop_position_reached=false;

    reloaded     = false;
    paused       = false;
    first_read   = true;

    grab_mouse   = false;
    mousemoved   = false;
    mousedragged = false;
    mouseclicked = false;

    take_screenshot = false;

    if(gGourceSettings.hide_mouse) {
        cursor.showCursor(false);
    }

    splash = -1.0;

    debug = false;
    trace_debug = false;

    frameExporter = 0;

    dirNodeTree = 0;
    userTree = 0;

    selectedFile = 0;
    hoverFile = 0;
    selectedUser = 0;
    hoverUser = 0;
    // Gource-Trace: cargar relaciones issue-commit
    loadTraceMetadata(
    "trace_metadata.csv"
);
    gtrLoadRelatedFiles("issue_files.csv");

    loadIssueLifetimes();
    loadIssueTitles();
    date_x_offset = 0;
    starting_z = -300.0f;

    textbox = TextBox(fontmanager.grab(gGourceSettings.font_file, 18 * gGourceSettings.font_scale));
    textbox.setBrightness(0.5f);
    textbox.show();

    file_key = FileKey(1.0f);

    camera = ZoomCamera(vec3(0,0, starting_z), vec3(0.0, 0.0, 0.0), gGourceSettings.camera_zoom_default, gGourceSettings.camera_zoom_max);
    camera.setPadding(gGourceSettings.padding);

    setCameraMode(gGourceSettings.camera_mode);

    root = 0;

    //min physics rate 60fps (ie maximum allowed delta 1.0/60)
    max_tick_rate = 1.0 / 60.0;
    runtime = 0.0f;
    frameskip = 0;
    framecount = 0;

    reset();

    logmill = new RLogMill(logfile);

    if(exporter!=0) setFrameExporter(exporter, gGourceSettings.output_framerate);

    //if recording a video or in demo mode, or multiple repos, the slider is initially hidden
    if(exporter==0 && gGourceSettings.repo_count==1) slider.show();
}

void Gource::writeCustomLog(const std::string& logfile, const std::string& output_file) {

    RLogMill logmill(logfile);
    RCommitLog* commitlog = logmill.getLog();

    // TODO: exception handling

    if(!commitlog) {
        std::string error = logmill.getError();
        if(!error.empty()) SDLAppQuit(error);
        return;
    }

    RCommit commit;

    FILE* fh = stdout;

    if(output_file != "-") {
        fh = fopen(output_file.c_str(), "w");

        if(!fh) return;
    }

    while(!commitlog->isFinished()) {

        RCommit commit;

        if(!commitlog->nextCommit(commit)) {
             if(!commitlog->isSeekable()) {
                 break;
             }
            continue;
        }

        for(std::list<RCommitFile>::iterator it = commit.files.begin(); it != commit.files.end(); it++) {
            RCommitFile& cf = *it;
            fprintf(fh, "%lld|%s|%s|%s\n", (long long int) commit.timestamp, commit.username.c_str(), cf.action.c_str(), cf.filename.c_str());
        }

        commit.files.clear();
    }

    if(output_file != "-") fclose(fh);
}

Gource::~Gource() {
    reset();

    if(logmill!=0)   delete logmill;
    if(root!=0)      delete root;

    //reset settings
    gGourceSettings.setGourceDefaults();
}

void Gource::init() {
}

void Gource::unload() {

    file_vbo.unload();
    user_vbo.unload();
    edge_vbo.unload();
    action_vbo.unload();
    bloom_vbo.unload();

}

void Gource::reload() {
    reloaded = true;
}

void Gource::quit() {
}

void Gource::update(float t, float dt) {

    float scaled_dt = std::min(dt, max_tick_rate);

    //if exporting a video use a fixed tick rate rather than time based
    if(frameExporter != 0) {
        scaled_dt = max_tick_rate;
    }

    //apply time scaling
    scaled_dt *= gGourceSettings.time_scale;

    //have to manage runtime internally as we're messing with dt
    if(!paused) runtime += scaled_dt;

    if(gGourceSettings.stop_at_time > 0.0 && runtime >= gGourceSettings.stop_at_time) stop_position_reached = true;

    logic_time = SDL_GetTicks();

    logic(runtime, scaled_dt);

    logic_time = SDL_GetTicks() - logic_time;

    draw(runtime, scaled_dt);

    //extract frames based on frameskip setting if frameExporter defined
    if(frameExporter != 0 && commitlog && !gGourceSettings.shutdown) {
        if(framecount % (frameskip+1) == 0) {
            frameExporter->dump();
        }
    }

    if(!gGourceSettings.hide_mouse) {
        //note: cursor uses real dt
        cursor.logic(dt);
        cursor.draw();
    }

    framecount++;
}

static std::string gtrFormatYMD(time_t t) {
    if(t <= 0) return std::string();

    char buf[32];
    struct tm* info = localtime(&t);
    if(info == 0) return std::string();

    strftime(buf, sizeof(buf), "%Y-%m-%d", info);
    return std::string(buf);
}

static time_t gtrDayStart(time_t t) {
    if(t <= 0) return 0;

    struct tm info = *localtime(&t);
    info.tm_hour = 0;
    info.tm_min = 0;
    info.tm_sec = 0;
    info.tm_isdst = -1;
    return mktime(&info);
}

static time_t gtrDayEnd(time_t t) {
    time_t start = gtrDayStart(t);
    return start > 0 ? start + 86399 : t;
}

static bool gtrSameDay(time_t a, time_t b) {
    if(a <= 0 || b <= 0) return a == b;

    struct tm ta = *localtime(&a);
    struct tm tb = *localtime(&b);

    return ta.tm_year == tb.tm_year && ta.tm_mon == tb.tm_mon &&
           ta.tm_mday == tb.tm_mday;
}

static bool gtrParseYMD(const std::string& text, time_t& out) {
    if(text.size() != 10 || text[4] != '-' || text[7] != '-') return false;

    int year = 0, month = 0, day = 0;
    if(sscanf(text.c_str(), "%4d-%2d-%2d", &year, &month, &day) != 3) return false;
    if(year < 1970 || year > 9999 || month < 1 || month > 12 ||
       day < 1 || day > 31) return false;

    struct tm info = {};
    info.tm_year = year - 1900;
    info.tm_mon  = month - 1;
    info.tm_mday = day;
    info.tm_hour = 12;
    info.tm_min  = 0;
    info.tm_sec  = 0;
    info.tm_isdst = -1;

    time_t timestamp = mktime(&info);
    if(timestamp == (time_t)-1) return false;

    struct tm* check = localtime(&timestamp);
    if(check == 0 || check->tm_year + 1900 != year ||
       check->tm_mon + 1 != month || check->tm_mday != day) return false;

    out = timestamp;
    return true;
}

static time_t gtrShiftMonth(time_t t, int delta) {
    if(t <= 0) return t;

    struct tm info = *localtime(&t);
    int year  = info.tm_year + 1900;
    int month = info.tm_mon + 1;
    int day   = info.tm_mday;

    month += delta;
    while(month < 1)  { month += 12; year--; }
    while(month > 12) { month -= 12; year++; }

    static const int days_in_month[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int max_day = days_in_month[month-1];
    bool leap = (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
    if(month == 2 && leap) max_day = 29;
    if(day > max_day) day = max_day;

    struct tm out = {};
    out.tm_year = year - 1900;
    out.tm_mon  = month - 1;
    out.tm_mday = day;
    out.tm_hour = 12;
    out.tm_min  = 0;
    out.tm_sec  = 0;
    out.tm_isdst = -1;

    return mktime(&out);
}

void Gource::buildTimelineIndex() {
    timelineEvents.clear();
    timelineStart = 0;
    timelineEnd = 0;
    timelineIndexReady = false;

    if(commitlog == 0 || !commitlog->isSeekable()) return;

    commitlog->seekTo(0.0f);

    while(!commitlog->isFinished()) {
        RCommit commit;

        if(!commitlog->nextCommit(commit)) {
            if(!commitlog->isSeekable()) break;
            continue;
        }

        if(commit.timestamp > 0) timelineEvents.push_back(commit.timestamp);
    }

    // Dejar el log listo para la reproduccion normal.
    commitlog->seekTo(0.0f);

    if(timelineEvents.empty()) return;

    std::sort(timelineEvents.begin(), timelineEvents.end());

    timelineStart = timelineEvents.front();
    timelineEnd   = timelineEvents.back();

    if(timelineEnd <= timelineStart) timelineEnd = timelineStart + 86400;

    timelineIndexReady = true;

    rangeStart = timelineStart;
    rangeEnd = timelineEnd;
    rangeFinished = false;

    slider.setTimeline(timelineStart, timelineEnd);

    // Obtener las fechas de creacion de issues.
    std::vector<time_t> issueDates;

    for(size_t i = 0;
        i < issueLifetimes.size();
        ++i) {

        const IssueLifetime& issue =
            issueLifetimes[i];

        if(issue.opened > 0) {
            issueDates.push_back(
                (time_t)issue.opened
            );
        }
    }

    slider.setIssueActivity(issueDates);
}

float Gource::timelinePercentForTime(time_t t) const {

    if(!timelineIndexReady ||
       rangeEnd <= rangeStart)
        return 0.0f;

    if(t <= rangeStart)
        return 0.0f;

    if(t >= rangeEnd)
        return 1.0f;

    return (float)(
        (double)(t - rangeStart) /
        (double)(rangeEnd - rangeStart)
    );
}

time_t Gource::timelineTimeAtPercent(
    float percent
) const {

    if(!timelineIndexReady ||
       timelineEvents.empty())
        return 0;

    percent = std::max(
        0.0f,
        std::min(1.0f, percent)
    );

    double span =
        (double)(rangeEnd - rangeStart);

    return rangeStart +
        (time_t)(span * (double)percent);
}

time_t Gource::effectiveEventAtOrBefore(time_t t) const {
    if(timelineEvents.empty()) return 0;

    std::vector<time_t>::const_iterator it =
        std::upper_bound(timelineEvents.begin(), timelineEvents.end(), t);

    if(it == timelineEvents.begin()) return timelineEvents.front();

    --it;
    return *it;
}

bool Gource::timelineHasEventOnDay(time_t t) const {
    if(timelineEvents.empty() || t <= 0) return false;

    time_t day_start = gtrDayStart(t);
    std::vector<time_t>::const_iterator it =
        std::lower_bound(timelineEvents.begin(), timelineEvents.end(), day_start);

    return it != timelineEvents.end() && gtrSameDay(*it, day_start);
}

float Gource::replayProgress() const {
    if(!seekReplay) return 1.0f;
    if(timelineEnd <= timelineStart || seekReplayTarget <= timelineStart) return 1.0f;
    if(lasttime <= 0) return 0.0f;

    float progress = (float)((double)(lasttime - timelineStart) /
                             (double)(seekReplayTarget - timelineStart));
    return std::max(0.0f, std::min(1.0f, progress));
}

//peek at the date under the mouse pointer on the slider
std::string Gource::dateAtPosition(float percent) {

    if(!timelineIndexReady || timelineEvents.empty())
        return std::string();

    time_t t = timelineTimeAtPercent(percent);

    return gtrFormatYMD(t);
}

void Gource::seekToTime(time_t target) {
    if(commitlog == 0 || !commitlog->isSeekable() ||
       !timelineIndexReady || timelineEvents.empty()) return;

    if(target < rangeStart) target = rangeStart;
    if(target > rangeEnd) target = rangeEnd;

    rangeFinished = false;

    requestedTime = target;
    hasRequestedTime = true;

    effectiveTime = effectiveEventAtOrBefore(target);
    if(effectiveTime <= 0) effectiveTime = timelineEvents.front();

    if(paused || timelineDragging) paused = false;

    // Reconstruccion segura: limpiar el estado y releer TODOS los eventos
    // desde el inicio. El bucle normal de update procesa solo los que
    // tienen timestamp <= target; no se descarta ningun evento anterior.
    reset();
    commitlog->seekTo(0.0f);

    first_read = true;
    stop_position_reached = false;
    seekReplay = true;
    seekReplayTarget = target;

    currtime = target;
    lasttime = 0;
    subseconds = 0.0f;

    // Primera tanda; las siguientes se leen en update() mientras dure el replay.
    readLog();
}

void Gource::seekMonth(int delta) {
    if(!timelineIndexReady || timelineEvents.empty()) return;

    time_t base = hasRequestedTime ? requestedTime
                                   : (lasttime > 0 ? lasttime : currtime);
    if(base <= 0) base = timelineStart;

    time_t target = gtrShiftMonth(base, delta);
    target = gtrDayEnd(target);

    if(target < timelineStart) target = timelineStart;
    if(target > timelineEnd) target = timelineEnd;

    seekToTime(target);
}

void Gource::resetDateRange() {

    if(!timelineIndexReady ||
       timelineEvents.empty()) return;

    // Recuperar las fechas originales.
    rangeStart = timelineStart;
    rangeEnd = timelineEnd;
    rangeFinished = false;

    // Restaurar la barra temporal.
    slider.setTimeline(rangeStart, rangeEnd);
    slider.setDateRange(rangeStart, rangeEnd);

    // Restaurar el histograma completo.
    std::vector<time_t> dates;

    for(size_t i = 0;
        i < issueLifetimes.size(); ++i) {

        time_t opened =
            (time_t)issueLifetimes[i].opened;

        if(opened >= rangeStart &&
           opened <= rangeEnd) {

            dates.push_back(opened);
        }
    }

    slider.setIssueActivity(dates);

    // Limpiar el editor de fechas.
    dateInputActive = false;
    dateInputMode = 0;
    dateInput.clear();
    dateInputError.clear();

    ganttScroll = 0;

    // Reconstruir desde el inicio original.
    seekToTime(rangeStart);
}

void Gource::applyDateInput() {

    if(!timelineIndexReady ||
       timelineEvents.empty()) {

        dateInputError = "Historial no disponible";
        return;
    }

    time_t selected = 0;

    if(!gtrParseYMD(dateInput, selected)) {
        dateInputError = "Formato: YYYY-MM-DD";
        return;
    }

    if(selected < gtrDayStart(timelineStart) ||
       selected > gtrDayStart(timelineEnd)) {

        dateInputError = "Fecha fuera del historial";
        return;
    }

    time_t newStart = rangeStart;
    time_t newEnd = rangeEnd;

    if(dateInputMode == 1) {

        newStart = std::max(
            timelineStart,
            gtrDayStart(selected)
        );

    } else if(dateInputMode == 2) {

        newEnd = std::min(
            timelineEnd,
            gtrDayEnd(selected)
        );
    }

    if(newStart >= newEnd) {

        dateInputError =
            "Inicio debe ser anterior al fin";

        return;
    }

    if(dateInputMode != 0) {

        rangeStart = newStart;
        rangeEnd = newEnd;
        rangeFinished = false;

        slider.setTimeline(rangeStart, rangeEnd);
        slider.setDateRange(rangeStart, rangeEnd);

        // Reconstruir histograma del intervalo.
        std::vector<time_t> dates;

        for(size_t i = 0;
            i < issueLifetimes.size();
            ++i) {

            time_t opened =
                (time_t)issueLifetimes[i].opened;

            if(opened >= rangeStart &&
               opened <= rangeEnd) {

                dates.push_back(opened);
            }
        }

        slider.setIssueActivity(dates);

        // Reconstruir grafo desde el inicio elegido.
        seekToTime(rangeStart);

    } else {

        time_t target = gtrDayEnd(selected);

        if(gtrDayStart(selected) >
               gtrDayStart(rangeEnd) ||
           target < rangeStart) {

            dateInputError =
                "Fecha fuera del intervalo";

            return;
        }

        seekToTime(std::min(target, rangeEnd));
    }

    dateInputActive = false;
    dateInput.clear();
    dateInputError.clear();
    dateInputMode = 0;
}

void Gource::openIssueInput() {
    dateInputActive = false;
    dateInputMode = 0;
    dateInput.clear();
    dateInputError.clear();

    issueInputActive = true;
    issueInput.clear();
    issueInputError.clear();
    issueSearchFound = false;
    issueSearchNumber = 0;
    issueSearchTitle.clear();
    issueSearchOpened = 0;
}

void Gource::closeIssueInput() {
    issueInputActive = false;
    issueInput.clear();
    issueInputError.clear();
    issueSearchFound = false;
    issueSearchNumber = 0;
    issueSearchTitle.clear();
    issueSearchOpened = 0;
}

void Gource::searchIssueInput() {
    issueInputError.clear();
    issueSearchFound = false;
    issueSearchNumber = 0;
    issueSearchTitle.clear();
    issueSearchOpened = 0;

    if(issueInput.empty()) {
        issueInputError = "Escriba un ID de issue";
        return;
    }

    const int number = std::atoi(issueInput.c_str());
    if(number <= 0) {
        issueInputError = "ID de issue invalido";
        return;
    }

    bool exists = false;
    for(size_t i=0; i<issueLifetimes.size(); ++i) {
        const IssueLifetime& issue = issueLifetimes[i];
        if(issue.number != number) continue;

        exists = true;
        if(issue.opened <= 0) continue;

        issueSearchFound = true;
        issueSearchNumber = number;
        issueSearchOpened = (time_t)issue.opened;

        std::map<int, std::string>::const_iterator title = issueTitles.find(number);
        issueSearchTitle = title == issueTitles.end() || title->second.empty()
                         ? "Titulo no disponible"
                         : title->second;
        return;
    }

    issueInputError = exists ? "Issue sin fecha de creacion valida"
                             : "Issue no encontrada en el repositorio";
}

void Gource::applyIssueInput() {

    // Buscar y confirmar con un solo Enter.
    searchIssueInput();

    if(!issueSearchFound) return;

    if(issueSearchOpened <= 0) {
        issueInputError = "Issue sin fecha valida";
        return;
    }

    const int number = issueSearchNumber;
    const time_t target = issueSearchOpened;

    // Respetar el intervalo seleccionado.
    if(target < rangeStart || target > rangeEnd) {
        issueInputError = "Issue fuera del intervalo";
        return;
    }

    std::string path;

    for(size_t i = 0; i < issueLifetimes.size(); ++i) {

        if(issueLifetimes[i].number == number) {
            path = issueLifetimes[i].path;
            break;
        }
    }

    if(path.empty()) {
        issueInputError = "Ruta no encontrada";
        return;
    }

    while(!path.empty() && path[0] == '/') {
        path.erase(0, 1);
    }

    // Cerrar el campo de busqueda.
    closeIssueInput();

    // Iniciar la reconstruccion.
    seekToTime(target);

    // Guardar la seleccion pendiente.
    pendingIssuePath = path;
    pendingIssueSelection = true;

    paused = false;
}

void Gource::completeIssueSelection() {

    if(!pendingIssueSelection || seekReplay)
        return;

    RFile* item = 0;

    std::map<std::string, RFile*>::iterator fi =
        files.find("/" + pendingIssuePath);

    if(fi == files.end()) {
        fi = files.find(pendingIssuePath);
    }

    if(fi != files.end()) {
        item = fi->second;
    }

    // Busqueda alternativa por ruta completa.
    if(item == 0) {

        for(std::map<std::string, RFile*>::iterator
            it = files.begin();
            it != files.end(); ++it) {

            if(it->second == 0)
                continue;

            std::string candidate =
                it->second->fullpath;

            while(!candidate.empty() &&
                  candidate[0] == '/') {

                candidate.erase(0, 1);
            }

            if(candidate == pendingIssuePath) {
                item = it->second;
                break;
            }
        }
    }

    pendingIssueSelection = false;
    pendingIssuePath.clear();

    // Pausar al finalizar la reconstruccion.
    paused = false;

    if(item == 0) {
        openIssueInput();
        issueInputError = "Nodo no encontrado";
        return;
    }

    // Seleccionar el issue automaticamente.
    selectFile(item);

    commitScroll = 0;
    gtrFilesScroll = 0;

    // Mostrar archivos relacionados.
    gtrFilesTab = true;

    updateTime(currtime);
}

void Gource::grabMouse(bool grab_mouse) {
    this->grab_mouse = grab_mouse;

#if SDL_VERSION_ATLEAST(2,0,0)
    if(grab_mouse) {
        if(!SDL_GetRelativeMouseMode()) {
            // NOTE: SDL_SetWindowGrab needed as well to work around this bug:
            // http://bugzilla.libsdl.org/show_bug.cgi?id=1967

            SDL_SetWindowGrab(display.sdl_window, SDL_TRUE);
            SDL_SetRelativeMouseMode(SDL_TRUE);
        }
    } else {
        if(SDL_GetRelativeMouseMode()) {
            SDL_SetWindowGrab(display.sdl_window, SDL_FALSE);
            SDL_SetRelativeMouseMode(SDL_FALSE);
            SDL_WarpMouseInWindow(display.sdl_window, mousepos.x, mousepos.y);
        }
    }
#endif

#if not SDL_VERSION_ATLEAST(2,0,0)
    if(!grab_mouse) {
        // restore old mouse position
        SDL_WarpMouse(mousepos.x, mousepos.y);
    }
#endif

    cursor.showCursor(!grab_mouse);
}

void Gource::mouseMove(SDL_MouseMotionEvent *e) {
    if(commitlog==0) return;
    if(gGourceSettings.disable_input) return;
    if(gGourceSettings.hide_mouse) return;

    // debugLog("mouse move %d, %d (change %d, %d)", e->x, e->y, e->xrel, e->yrel);

    if(grab_mouse) {
#if not SDL_VERSION_ATLEAST(2,0,0)
         int warp_x = display.width/2;
         int warp_y = display.height/2;

         //this is an even we generated by warping the mouse below
         if(e->x == warp_x && e->y == warp_y) return;

         SDL_WarpMouse(warp_x, warp_y);
#endif
    }

    bool rightmouse = cursor.rightButtonPressed();

    //move camera in direction the user dragged the mouse
    if(mousedragged || rightmouse) {
        vec2 mag( e->xrel, e->yrel );

        //if right mouse button is held while dragging, rotate tree instead of
        //moving camera

        if(rightmouse) {
            manual_rotate = true;
            if(fabs(mag.x) > fabs(mag.y)) {
                rotate_angle = std::min(1.0f, (float) fabs(mag.x) / 10.0f) * 5.0f * DEGREES_TO_RADIANS;
                if(mag.x < 0.0f) rotate_angle = -rotate_angle;
            } else {
                rotate_angle = std::min(1.0f, (float) fabs(mag.y) / 10.0f) * 5.0f * DEGREES_TO_RADIANS;
                if(mag.y < 0.0f) rotate_angle = -rotate_angle;
            }

            return;
        }

        cursor_move += mag;

        return;
    }

    if(grab_mouse) return;

    mousepos = vec2(e->x, e->y);
    mousemoved=true;

    cursor.updatePos(mousepos);

    // Actualizar la vista previa durante el arrastre.
    if(timelineDragging) {

        const Bounds2D& b = slider.getBounds();

        const float left = b.min.x + 8.0f;
        const float right = b.max.x - 8.0f;

        timelineDragPercent = std::max(
            0.0f,
            std::min(
                1.0f,
                (mousepos.x - left) /
                std::max(1.0f, right - left)
            )
        );

        slider.setCaption(
            dateAtPosition(timelineDragPercent)
        );

        return;
    }

    float pos;

    if(!gGourceSettings.hide_progress && slider.mouseOver(mousepos, &pos)) {
        std::string date = dateAtPosition(pos);
        slider.setCaption(date);
    }

}

void Gource::zoom(bool zoomin) {

    manual_zoom = true;

    float zoom_multi = 1.1;

    float distance = -camera.getDest().z;

    if(zoomin) {
        distance /= zoom_multi;

        if(distance < gGourceSettings.camera_zoom_min) distance = gGourceSettings.camera_zoom_min;
    } else {
        distance *= zoom_multi;

        if(distance > gGourceSettings.camera_zoom_max) distance = gGourceSettings.camera_zoom_max;
    }

    camera.setDistance(distance);
}

#if SDL_VERSION_ATLEAST(2,0,0)
void Gource::mouseWheel(SDL_MouseWheelEvent *e) {
    if(gGourceSettings.disable_input) return;

    if(e->y > 0) {
        zoom(true);
    }

    if(e->y < 0) {
        zoom(false);
    }
}

#endif

void Gource::mouseClick(SDL_MouseButtonEvent *e) {
    if(commitlog==0) return;
    if(gGourceSettings.disable_input) return;
    if(gGourceSettings.hide_mouse) return;
    mousepos = vec2(e->x, e->y);

    // Finalizar el arrastre y reconstruir el grafo.
    if(e->type == SDL_MOUSEBUTTONUP &&
    e->button == SDL_BUTTON_LEFT &&
    timelineDragging) {

        timelineDragging = false;
        mouseclicked = false;
        mousedragged = false;

        seekToTime(
            timelineTimeAtPercent(
                timelineDragPercent
            )
        );

        return;
    }
    //mouse click should stop the cursor being idle
    cursor.updatePos(mousepos);

    if(e->type == SDL_MOUSEBUTTONUP) {

        if(e->button == SDL_BUTTON_LEFT) {
            //stop dragging mouse, return the mouse to where
            //the user started dragging.
            mousedragged=false;
        }

        if(e->button == SDL_BUTTON_LEFT || e->button == SDL_BUTTON_RIGHT) {
            if(!cursor.buttonPressed()) {
                grabMouse(false);
            }
        }
    }

    if(e->type != SDL_MOUSEBUTTONDOWN) return;


#if not SDL_VERSION_ATLEAST(2,0,0)
    //wheel up
    if(e->button == SDL_BUTTON_WHEELUP) {
        zoom(true);
        return;
    }

    //wheel down
    if(e->button == SDL_BUTTON_WHEELDOWN) {
        zoom(false);
        return;
    }
#endif

    if(e->button == SDL_BUTTON_MIDDLE) {
        toggleCameraMode();
        return;
    }


    if(e->button == SDL_BUTTON_RIGHT) {
        grabMouse(true);
        return;
    }

    if(e->button == SDL_BUTTON_LEFT) {

        //mousepos = vec2(e->x, e->y);
        mouseclicked=true;

        if(canSeek()) {
            PositionSlider::Button button = slider.hitButton(mousepos);
            // Restaurar el historial completo.
            if(button == PositionSlider::BUTTON_RESET) {

                mouseclicked = false;
                mousedragged = false;
                timelineDragging = false;

                closeIssueInput();

                resetDateRange();

                return;
            }
            if(button == PositionSlider::BUTTON_START ||
            button == PositionSlider::BUTTON_END) {

                mouseclicked = false;
                mousedragged = false;
                timelineDragging = false;

                closeIssueInput();

                dateInputMode =
                    (button == PositionSlider::BUTTON_START)
                    ? 1 : 2;

                dateInputActive = true;
                dateInput.clear();
                dateInputError.clear();

                return;
            }

            if(button == PositionSlider::BUTTON_ISSUE) {
                openIssueInput();
                return;
            }
            if(button == PositionSlider::BUTTON_PREV) {
                seekMonth(-1);
                return;
            }
            if(button == PositionSlider::BUTTON_NEXT) {
                seekMonth(1);
                return;
            }

            float position;

            if(!gGourceSettings.hide_progress &&
            slider.click(mousepos, &position)) {

                timelineDragging = true;
                timelineDragPercent = position;

                mouseclicked = false;
                mousedragged = false;

                slider.setCaption(
                    dateAtPosition(position)
                );

                return;
            }
        }
    }
}

void Gource::showSplash() {
    splash = 15.0;
}

void Gource::setFrameExporter(FrameExporter* exporter, int video_framerate) {

    int gource_framerate = video_framerate;


    this->framecount = 0;
    this->frameskip  = 0;

    //calculate appropriate tick rate for video frame rate
    while(gource_framerate<60) {
        gource_framerate += video_framerate;
        this->frameskip++;
    }

    this->max_tick_rate = 1.0f / ((float) gource_framerate);

    this->frameExporter = exporter;
}

void Gource::setCameraMode(const std::string& mode) {
    setCameraMode(mode == "track");
}

void Gource::setCameraMode(bool track_users) {
    manual_rotate   = false;
    manual_zoom     = false;

    this->track_users = track_users;
    if(selectedUser!=0) camera.lockOn(track_users);

    manual_camera = false;

    gGourceSettings.camera_mode = track_users ? "track" : "overview";
}

void Gource::toggleCameraMode() {
    setCameraMode(!track_users);
}

//trace click of mouse on background
void Gource::selectBackground() {
    //is the left mouse button down?

    if(!cursor.leftButtonPressed()) return;

    selectUser(0);

    manual_camera = true;

    mousedragged=true;

    grabMouse(true);
}

//select a user, deselect current file/user
void Gource::selectUser(RUser* user) {
    //already selected do nothing
    if(user!=0 && selectedUser==user) return;

    if(selectedFile != 0) {
        selectedFile->setSelected(false);
        selectedFile = 0;
    }

    // deselect current user
    if(selectedUser != 0) {
        selectedUser->setSelected(false);
        selectedUser = 0;
    }

    //if no user return
    if(user == 0) {
        camera.lockOn(false);
        return;
    }

    selectedUser = user;

    //select user, lock on camera
    selectedUser->setSelected(true);

    if(track_users) camera.lockOn(true);
}

//select a file, deselect current file/user
void Gource::selectFile(RFile* file) {

    //already selected do nothing
    if(file!=0 && selectedFile==file) return;

    if(selectedUser != 0) {
        selectedUser->setSelected(false);
        selectedUser = 0;
    }

    // deselect current file
    if(selectedFile != 0) {
        selectedFile->setSelected(false);
        selectedFile = 0;
    }

    //if no file return
    if(file == 0) {
        return;
    }

    selectedFile = file;
    selectedFile->setSelected(true);

    printf("[TRACE] Archivo seleccionado: %s\n",selectedFile->fullpath.c_str());
    fflush(stdout);
}


void Gource::selectNextUser() {
    //debugLog("selectNextUser()\n");

    int currTagId = -1;

    if(selectedUser != 0) {
        currTagId = selectedUser->getTagID();
    }

    RUser* newSelectedUser = 0;

    // find next user after this user
    for(std::map<int,RUser*>::iterator it = tagusermap.begin(); it != tagusermap.end(); it++) {
        RUser* user = it->second;

        if(!user->isInactive() && user->getTagID() > currTagId && user->getAlpha() >= 1.0) {
            newSelectedUser = user;
            break;
        }
    }

    // just get first user
    if(newSelectedUser == 0) {

        for(std::map<int,RUser*>::iterator it = tagusermap.begin(); it != tagusermap.end(); it++) {
            RUser* user = it->second;

            if(!user->isInactive() && user->getAlpha() >= 1.0) {
                newSelectedUser = user;
                break;
            }
        }
    }

    selectUser(newSelectedUser);
}

void Gource::keyPress(SDL_KeyboardEvent *e) {
    if (gGourceSettings.disable_input) return;

    if (e->type == SDL_KEYUP) return;

    // Restaurar todo el historial del repositorio.
    if(e->type == SDL_KEYDOWN &&
    e->keysym.sym == SDLK_F5) {

        resetDateRange();
        return;
    }

    // GTR-TIMELINE-2026-v1: F6 abre un selector de fecha exacta YYYY-MM-DD.
    if(e->type == SDL_KEYDOWN && e->keysym.sym == SDLK_F6) {
        closeIssueInput();
        dateInputMode = 0;
        dateInputActive = !dateInputActive;
        dateInput.clear();
        dateInputError.clear();
        return;
    }

    // GTR-ISSUE-SEARCH-2026-v1: F7 abre la busqueda por ID de issue.
    if(e->type == SDL_KEYDOWN && e->keysym.sym == SDLK_F7) {
        openIssueInput();
        return;
    }

    if(issueInputActive) {
        if(e->type != SDL_KEYDOWN) return;

        if(e->keysym.sym == SDLK_ESCAPE) {
            closeIssueInput();
            return;
        }

        if(e->keysym.sym == SDLK_RETURN || e->keysym.sym == SDLK_KP_ENTER) {
            applyIssueInput();
            return;
        }

        if(e->keysym.sym == SDLK_BACKSPACE) {
            if(!issueInput.empty()) issueInput.erase(issueInput.size()-1);
            issueInputError.clear();
            issueSearchFound = false;
            return;
        }

        if(e->keysym.sym == SDLK_DELETE) {
            issueInput.clear();
            issueInputError.clear();
            issueSearchFound = false;
            return;
        }

        int ch = 0;
        if(e->keysym.sym >= SDLK_0 && e->keysym.sym <= SDLK_9) {
            ch = '0' + (e->keysym.sym - SDLK_0);
        } else if(e->keysym.sym >= SDLK_KP_0 && e->keysym.sym <= SDLK_KP_9) {
            ch = '0' + (e->keysym.sym - SDLK_KP_0);
        }

        if(ch != 0 && issueInput.size() < 9) {
            issueInput += (char)ch;
            issueInputError.clear();
            issueSearchFound = false;
        }

        return;
    }

    if(dateInputActive) {
        if(e->type != SDL_KEYDOWN) return;

        if(e->keysym.sym == SDLK_ESCAPE) {
            dateInputActive = false;
            dateInputMode = 0;
            dateInput.clear();
            dateInputError.clear();
            return;
        }

        if(e->keysym.sym == SDLK_RETURN || e->keysym.sym == SDLK_KP_ENTER) {
            applyDateInput();
            return;
        }

        if(e->keysym.sym == SDLK_BACKSPACE) {
            if(!dateInput.empty()) dateInput.erase(dateInput.size()-1);
            dateInputError.clear();
            return;
        }

        if(e->keysym.sym == SDLK_DELETE) {
            dateInput.clear();
            dateInputError.clear();
            return;
        }

        int ch = 0;
        if(e->keysym.sym >= SDLK_0 && e->keysym.sym <= SDLK_9) {
            ch = '0' + (e->keysym.sym - SDLK_0);
        } else if(e->keysym.sym >= SDLK_KP_0 && e->keysym.sym <= SDLK_KP_9) {
            ch = '0' + (e->keysym.sym - SDLK_KP_0);
        } else if(e->keysym.sym == SDLK_MINUS || e->keysym.sym == SDLK_KP_MINUS) {
            ch = '-';
        }

        if(ch != 0 && dateInput.size() < 10) {
            dateInput += (char)ch;
            dateInputError.clear();
        }

        // Mientras el selector esta abierto, no ejecutar atajos de Gource.
        return;
    }

    // GTR-RELATED-FILES-2026-v1: F9 cambia el detalle; Shift+PgUp/PgDn recorre archivos.
    if(e->type==SDL_KEYDOWN) {
        if(e->keysym.sym==SDLK_F9) {
            gtrFilesTab=!gtrFilesTab;
            gtrFilesScroll=0;
            return;
        }
        if(gtrFilesTab && (e->keysym.mod & KMOD_SHIFT)) {
            if(e->keysym.sym==SDLK_PAGEUP) {
                gtrFilesScroll=std::max(0,gtrFilesScroll-5);
                return;
            }
            if(e->keysym.sym==SDLK_PAGEDOWN) {
                gtrFilesScroll+=5;
                return;
            }
        }
    }

    // GTR-UX-PALETA-2026: desplazamiento de lista y commits.
    if(e->type == SDL_KEYDOWN) {
        const bool shift=(e->keysym.mod & KMOD_SHIFT)!=0;
        // F8: alternar issues recientes / todas las abiertas.
        if(e->keysym.sym==SDLK_F8) {
            ganttRecentOnly = !ganttRecentOnly;
            ganttScroll = 0;
            return;
        }
        if(e->keysym.sym==SDLK_PAGEUP) {
            if(shift) commitScroll=std::max(0,commitScroll-5);
            else ganttScroll=std::max(0,ganttScroll-5);
            return;
        }
        if(e->keysym.sym==SDLK_PAGEDOWN) {
            if(shift) commitScroll+=5;
            else ganttScroll+=5;
            return;
        }
    }


    if (e->type == SDL_KEYDOWN) {


#if SDL_VERSION_ATLEAST(2,0,0)
        bool key_escape       = e->keysym.sym == SDLK_ESCAPE;
        bool key_tab          = e->keysym.sym == SDLK_TAB;
        bool key_space        = e->keysym.sym == SDLK_SPACE;
        bool key_plus         = e->keysym.sym == SDLK_PLUS;
        bool key_equals       = e->keysym.sym == SDLK_EQUALS;
        bool key_minus        = e->keysym.sym == SDLK_MINUS;
        bool key_leftbracket  = e->keysym.sym == SDLK_LEFTBRACKET;
        bool key_rightbracket = e->keysym.sym == SDLK_RIGHTBRACKET;
        bool key_comma        = e->keysym.sym == SDLK_COMMA;
        bool key_period       = e->keysym.sym == SDLK_PERIOD;
        bool key_slash        = e->keysym.sym == SDLK_SLASH;
#else
        bool key_escape       = e->keysym.unicode == SDLK_ESCAPE;
        bool key_tab          = e->keysym.unicode == SDLK_TAB;
        bool key_space        = e->keysym.unicode == SDLK_SPACE;
        bool key_plus         = e->keysym.unicode == SDLK_PLUS;
        bool key_equals       = e->keysym.unicode == SDLK_EQUALS;
        bool key_minus        = e->keysym.unicode == SDLK_MINUS;
        bool key_leftbracket  = e->keysym.unicode == SDLK_LEFTBRACKET;
        bool key_rightbracket = e->keysym.unicode == SDLK_RIGHTBRACKET;
        bool key_comma        = e->keysym.unicode == SDLK_COMMA;
        bool key_period       = e->keysym.unicode == SDLK_PERIOD;
        bool key_slash        = e->keysym.unicode == SDLK_SLASH;
#endif
        if (key_escape) {
            quit();
        }

        if(commitlog==0) return;

        if(e->keysym.sym == SDLK_F12) {
            take_screenshot = true;
        }

        if (e->keysym.sym == SDLK_q) {
            debug = !debug;
        }

        if (e->keysym.sym == SDLK_w) {
            trace_debug = !trace_debug;
        }

        if (e->keysym.sym == SDLK_l) {
            showTraceLegend = !showTraceLegend;
        }

        if (e->keysym.sym == SDLK_m) {

            //toggle mouse visibility unless mouse clicked/pressed/dragged
            if(!(mousedragged || mouseclicked || cursor.leftButtonPressed() )) {

                if(!cursor.isHidden()) {
                    cursor.showCursor(false);
                    gGourceSettings.hide_mouse = true;
                } else {
                    cursor.showCursor(true);
                    gGourceSettings.hide_mouse = false;
                }
            }
        }

        if (e->keysym.sym == SDLK_n) {
            idle_time = gGourceSettings.auto_skip_seconds;
        }

        if (e->keysym.sym == SDLK_y) {
            gGourceQuadTreeDebug = !gGourceQuadTreeDebug;
        }

        if (e->keysym.sym == SDLK_t) {
            gGourceSettings.hide_tree = !gGourceSettings.hide_tree;
        }

        if (e->keysym.sym == SDLK_g) {
            gGourceSettings.hide_users = !gGourceSettings.hide_users;
        }

        if (e->keysym.sym == SDLK_u) {

            if(gGourceSettings.hide_usernames && !gGourceSettings.highlight_all_users) {
                gGourceSettings.hide_usernames      = false;
                gGourceSettings.highlight_all_users = true;

            } else if (gGourceSettings.highlight_all_users && !gGourceSettings.hide_usernames) {
                gGourceSettings.hide_usernames      = false;
                gGourceSettings.highlight_all_users = false;
            } else {
                gGourceSettings.hide_usernames      = true;
                gGourceSettings.highlight_all_users = false;
            }

        }

        if (e->keysym.sym == SDLK_d) {
            if(gGourceSettings.hide_dirnames && !gGourceSettings.highlight_dirs) {

                gGourceSettings.hide_dirnames  = false;
                gGourceSettings.highlight_dirs = true;

            } else if(gGourceSettings.highlight_dirs && !gGourceSettings.hide_dirnames) {

                gGourceSettings.hide_dirnames  = false;
                gGourceSettings.highlight_dirs = false;

            } else {
                gGourceSettings.hide_dirnames  = true;
                gGourceSettings.highlight_dirs = false;
            }
        }

        if (e->keysym.sym == SDLK_f) {

            if(gGourceSettings.hide_filenames && !gGourceSettings.file_extensions) {
                gGourceSettings.hide_filenames  = false;
            } else if(!gGourceSettings.hide_filenames && gGourceSettings.file_extensions) {
                gGourceSettings.file_extensions = false;
                gGourceSettings.hide_filenames = true;
            } else {
                gGourceSettings.file_extensions = true;
                gGourceSettings.hide_filenames  = false;
            }
        }

        if (e->keysym.sym == SDLK_r) {
            gGourceSettings.hide_root = !gGourceSettings.hide_root;
        }

        if (e->keysym.sym == SDLK_k) {
            gGourceSettings.show_key = !gGourceSettings.show_key;
        }

        if(e->keysym.sym == SDLK_c) {
            splash = 15.0f;
        }

        if (e->keysym.sym == SDLK_v) {
            toggleCameraMode();
        }

        if (e->keysym.sym == SDLK_p) {
            if(GLEW_VERSION_2_0 && bloom_shader != 0) {
                gGourceSettings.ffp = !gGourceSettings.ffp;
            }
        }

        if (e->keysym.sym == SDLK_z) {
            gGourceGravity = !gGourceGravity;
        }

        if (e->keysym.sym == SDLK_s) {
            recolour=true;
        }

        if(key_tab) {
            selectNextUser();
        }

        if (key_space) {
            paused = !paused;
        }

        if (key_equals || key_plus) {
            if(gGourceSettings.days_per_second>=1.0) {
                gGourceSettings.days_per_second = std::min(30.0f, floorf(gGourceSettings.days_per_second) + 1.0f);
            } else {
                gGourceSettings.days_per_second = std::min(1.0f, gGourceSettings.days_per_second * 2.0f);
            }
        }

        if (key_minus) {
            if(gGourceSettings.days_per_second>1.0) {
                gGourceSettings.days_per_second = std::max(0.0f, floorf(gGourceSettings.days_per_second) - 1.0f);
            } else {
                gGourceSettings.days_per_second = std::max(0.0f, gGourceSettings.days_per_second * 0.5f);
            }
        }

        if(e->keysym.sym == SDLK_KP_MINUS) {
            zoom(true);
        }

        if(e->keysym.sym == SDLK_KP_PLUS) {
            zoom(false);
        }

        if(key_leftbracket) {
            gGourceForceGravity /= 1.1;
        }

        if(key_rightbracket) {
            gGourceForceGravity *= 1.1;
        }

        if(key_period) {

            if(gGourceSettings.time_scale>=1.0) {
                gGourceSettings.time_scale = std::min(4.0f, floorf(gGourceSettings.time_scale) + 1.0f);
            } else {
                gGourceSettings.time_scale = std::min(1.0f, gGourceSettings.time_scale * 2.0f);
            }
        }

        if(key_comma) {

            if(gGourceSettings.time_scale>1.0) {
                gGourceSettings.time_scale = std::max(0.0f, floorf(gGourceSettings.time_scale) - 1.0f);
            } else {
                gGourceSettings.time_scale = std::max(0.25f, gGourceSettings.time_scale * 0.5f);
            }
        }

        if(key_slash) {
            gGourceSettings.time_scale = 1.0f;
        }
    }
}

void Gource::reset() {
    camera.reset();
    user_bounds.reset();
    active_user_bounds.reset();
    dir_bounds.reset();
    commitqueue.clear();
    tagusermap.clear();
    gGourceRemovedFiles.clear();

    if(userTree!=0) delete userTree;
    if(dirNodeTree!=0) delete dirNodeTree;

    recolour = false;

    userTree = 0;
    dirNodeTree = 0;

    selectedFile = 0;
    hoverFile = 0;

    use_selection_bounds = false;
    selection_bounds.reset();

    manual_rotate   = false;
    manual_zoom     = false;
    rotation_remaining_angle = 0.0f;

    message_timer = 0.0f;

    cursor_move = vec2(0.0f, 0.0f);

    selectedUser = 0;
    hoverUser = 0;

    manual_camera = false;

    grab_mouse = false;

    mouseclicked=false;
    mousemoved=false;
    mousedragged = false;

    commitqueue_max_size = 100;

    rotate_angle = 0.0f;

    if(root!=0) delete root;
    root = new RDirNode(0, "/");

    //delete users
    for(std::map<std::string,RUser*>::iterator it = users.begin(); it != users.end(); it++) {
        delete it->second;
    }

    users.clear();

    //delete
    for(std::map<std::string,RFile*>::iterator it = files.begin(); it != files.end(); it++) {
        delete it->second;
    }

    for(std::list<RCaption*>::iterator it = captions.begin(); it!=captions.end();it++) {
        delete (*it);
    }

    for(std::list<RCaption*>::iterator it = active_captions.begin(); it!=active_captions.end();it++) {
        delete (*it);
    }

    files.clear();
    captions.clear();
    active_captions.clear();

    last_percent = 0.0;

    file_key.clear();

    idle_time=0;
    currtime=0;
    lasttime=0;
    subseconds=0.0;
    tag_seq = 1;
    commit_seq = 1;
}

void Gource::deleteFile(RFile* file) {
    //debugLog("removing file %s\n", file->fullpath.c_str());

    root->removeFile(file);

    if(hoverFile == file) {
        hoverFile = 0;
    }

    if(selectedFile == file) {
        selectFile(0);
    }

    //remove from any users with actions against this file - wrong way around? meh
    for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
        RUser* user = it->second;

        user->fileRemoved(file);
    }

    files.erase(file->fullpath);
    file_key.dec(file);

    //debugLog("removed file %s\n", file->fullpath.c_str());

    delete file;
}


RFile* Gource::addFile(const RCommitFile& cf) {

    //if we already have max files in circulation
    //we cant add any more
    if(gGourceSettings.max_files > 0 && files.size() >= gGourceSettings.max_files) return 0;

    //see if this is a directory
    std::string file_as_dir = cf.filename;
    if(file_as_dir[file_as_dir.size()-1] != '/') file_as_dir.append("/");

    if(root->isDir(file_as_dir)) return 0;

    int tagid = tag_seq++;

    RFile* file = new RFile(cf.filename, cf.colour, vec2(0.0,0.0), tagid);

    files[cf.filename] = file;

    root->addFile(file);

    file_key.inc(file);

    while(root->getParent() != 0) {
        debugLog("parent changed to %s", root->getPath().c_str());
        root = root->getParent();
    }

    return file;
}

RUser* Gource::addUser(const std::string& username) {

    vec2 pos;

    if(dir_bounds.area() > 0) {
        pos = dir_bounds.centre();
    } else {
        pos = vec2(0,0);
    }

    int tagid = tag_seq++;

    RUser* user = new RUser(username, pos, tagid);

    users[username]   = user;
    tagusermap[tagid] = user;

    //debugLog("added user %s, tagid = %d\n", username.c_str(), tagid);

    return user;
}

void Gource::deleteUser(RUser* user) {

    if(hoverUser == user) {
        hoverUser = 0;
    }

    if(selectedUser == user) {
        selectUser(0);
    }

    users.erase(user->getName());
    tagusermap.erase(user->getTagID());

    //debugLog("deleted user %s, tagid = %d\n", user->getName().c_str(), user->getTagID());

    delete user;
}

bool Gource::canSeek() {
    if(gGourceSettings.hide_progress || commitlog == 0 || !commitlog->isSeekable()) return false;

    return true;
}

void Gource::seekTo(float percent) {
    //debugLog("seekTo(%.2f)\n", percent);

    if(commitlog == 0 || !commitlog->isSeekable()) return;

    // end pause
    if(paused) paused = false;

    reset();

    commitlog->seekTo(percent);
}

Regex caption_regex("^(?:\\xEF\\xBB\\xBF)?([^|]+)\\|(.+)$");

void Gource::loadCaptions() {
    if(!gGourceSettings.caption_file.size()) return;

    std::ifstream cf(gGourceSettings.caption_file.c_str());

    if(!cf.is_open()) return;

    std::string line;
    std::vector<std::string> matches;

    time_t last_timestamp = 0;

    while(std::getline(cf, line)) {

        ConfFile::trim(line);

        if(!caption_regex.match(line, &matches)) continue;

        time_t timestamp;

        // Allow timestamp to be a string
        if(matches[0].size() > 1 && matches[0].find("-", 1) != std::string::npos) {
            if(!SDLAppSettings::parseDateTime(matches[0], timestamp))
                continue;
        } else {
            timestamp = (time_t) atoll(matches[0].c_str());
            if(!timestamp && matches[0] != "0")
                continue;
        }

        std::string caption = RCommitLog::filter_utf8(matches[1]);

        //ignore older captions
        if(timestamp < currtime) continue;

        //ignore out of order captions
        if(timestamp < last_timestamp) continue;

        last_timestamp = timestamp;

        //fprintf(stderr, "%d %s\n", timestamp, matches[1].c_str());

        captions.push_back(new RCaption(caption, timestamp, fontcaption));
    }

    //fprintf(stderr, "loaded %d captions\n", captions.size());

}

void Gource::readLog() {
    if(stop_position_reached) return;

    //debugLog("readLog()\n");

    // read commits until either we are ahead of currtime
    while((commitlog->hasBufferedCommit() || !commitlog->isFinished()) && (commitqueue.empty() || (commitqueue.back().timestamp <= currtime && commitqueue.size() < commitqueue_max_size)) ) {

        RCommit commit;

        if(!commitlog->nextCommit(commit)) {
            if(!commitlog->isSeekable()) {
                break;
            }
            continue;
        }

        if(!seekReplay && gGourceSettings.stop_timestamp != 0 && commit.timestamp > gGourceSettings.stop_timestamp) {
            stop_position_reached = true;
            break;
        }

        commitqueue.push_back(commit);
    }

    if(first_read && commitqueue.empty()) {
        throw SDLAppException("no commits found");
    }

    first_read = false;

    if(!commitlog->isFinished() && commitlog->isSeekable()) {
        last_percent = commitlog->getPercent();
        slider.setPercent(last_percent);
    }

    bool is_finished = commitlog->isFinished();


    if(
       !seekReplay && (
       // end reached
       (gGourceSettings.stop_at_end && is_finished)

       // stop position reached
       || (gGourceSettings.stop_position > 0.0 && commitlog->isSeekable() && (is_finished || last_percent >= gGourceSettings.stop_position))
       )
    ) {
        stop_position_reached = true;
    }

    if(!seekReplay && (is_finished || stop_position_reached) && gGourceSettings.file_idle_time_at_end > 0.0f) {
      gGourceSettings.file_idle_time = gGourceSettings.file_idle_time_at_end;
    }

    // useful to figure out where we have crashes
    //debugLog("current date: %s\n", displaydate.c_str());
}

void Gource::processCommit(const RCommit& commit, float t) {

        // Filtrar eventos fuera del intervalo seleccionado.
    if(timelineIndexReady) {
        if(commit.timestamp < rangeStart ||
           commit.timestamp > rangeEnd) {
            return;
        }
    }
    //find files of this commit or create it
    for(std::list<RCommitFile>::const_iterator it = commit.files.begin(); it != commit.files.end(); it++) {

        const RCommitFile& cf = *it;
        RFile* file = 0;

        //is this a directory (ends in slash)
        //deleting a directory - find directory: then for each file, remove each file

        if(!cf.filename.empty() && cf.filename[cf.filename.size()-1] == '/') {

            //ignore unless it is a delete: we cannot 'add' or 'modify' a directory
            //as its not a physical entity in Gource, only files are.

            if(cf.action != "D") continue;

            std::list<RDirNode*> dirs;

            root->findDirs(cf.filename, dirs);

            for(std::list<RDirNode*>::iterator it = dirs.begin(); it != dirs.end(); it++) {

                RDirNode* dir = (*it);

                //fprintf(stderr, "deleting everything under %s because of %s\n", dir->getPath().c_str(), cf.filename.c_str());

                //foreach dir files
                std::list<RFile*> dir_files;

                dir->getFilesRecursive(dir_files);

                for(std::list<RFile*>::iterator it = dir_files.begin(); it != dir_files.end(); it++) {
                    RFile* file = *it;

                    addFileAction(commit, cf, file, t);
                }
            }

            continue;
        }

        std::map<std::string, RFile*>::iterator seen_file = files.find(cf.filename);
        if(seen_file != files.end()) file = seen_file->second;

        if(file == 0) {
            file = addFile(cf);

            if(!file) continue;
        }

        addFileAction(commit, cf, file, t);
    }
}

void Gource::addFileAction(const RCommit& commit, const RCommitFile& cf, RFile* file, float t) {
    //create user if havent yet. do it here to ensure at least one of there files
    //was added (incase we hit gGourceSettings.max_files)

    //find user of this commit or create them
    RUser* user = 0;

    //see if user already exists
    std::map<std::string, RUser*>::iterator seen_user = users.find(commit.username);
    if(seen_user != users.end()) user = seen_user->second;

    if(user == 0) {
        user = addUser(commit.username);

        if(gGourceSettings.highlight_all_users) user->setHighlighted(true);
        else {

            // set the highlighted flag if name matches a highlighted user
            for(std::vector<std::string>::iterator hi = gGourceSettings.highlight_users.begin(); hi != gGourceSettings.highlight_users.end(); hi++) {
                std::string highlight = *hi;

                if(!highlight.empty() && user->getName() == highlight) {
                    user->setHighlighted(true);
                    break;
                }
            }
        }
    }

    //create action

    RAction* userAction = 0;

    commit_seq++;

    if(cf.action == "D") {
        userAction = new RemoveAction(user, file, commit.timestamp, t);
    } else {
        if(cf.action == "A") {
            userAction = new CreateAction(user, file, commit.timestamp, t);
        } else {
            userAction = new ModifyAction(user, file, commit.timestamp, t, cf.colour);
        }
    }

    user->addAction(userAction);
}

void Gource::interactUsers() {


    // update quad tree
    Bounds2D quadtreebounds = user_bounds;

    quadtreebounds.min -= vec2(1.0f, 1.0f);
    quadtreebounds.max += vec2(1.0f, 1.0f);

    update_user_tree_time = SDL_GetTicks();

    if(userTree != 0) delete userTree;

    int max_depth = 1;

    //dont use deep quad tree initially when all the nodes are in one place
    if(dir_bounds.area() > 10000.0) {
        max_depth = gGourceMaxQuadTreeDepth;
    }

    userTree = new QuadTree(quadtreebounds, max_depth, 1);

    for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
        RUser* user = it->second;

        userTree->addItem(user);
    }

    //move users - interact with other users and files
    for(std::map<std::string,RUser*>::iterator ait = users.begin(); ait!=users.end(); ait++) {

        RUser* a = ait->second;

        UserForceFunctor uff(a);
        userTree->visitItemsInBounds(a->quadItemBounds, uff);
        gGourceUserInnerLoops += uff.getLoopCount();

        a->applyForceToActions();
    }

    update_user_tree_time = SDL_GetTicks() - update_user_tree_time;
}

void Gource::updateBounds() {

    user_bounds.reset();
    active_user_bounds.reset();

    for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
        RUser* user = it->second;

        user->updateQuadItemBounds();
        user_bounds.update(user->quadItemBounds);

        if(!user->isIdle()) {
            active_user_bounds.update(user->quadItemBounds);
        }

    }

    dir_bounds.reset();

    for(std::map<std::string,RDirNode*>::iterator it = gGourceDirMap.begin(); it!=gGourceDirMap.end(); it++) {
        RDirNode* node = it->second;

        if(node->isVisible()) {
            node->updateQuadItemBounds();
            dir_bounds.update(node->quadItemBounds);
        }
    }
}


void Gource::updateUsers(float t, float dt) {
    std::vector<RUser*> inactiveUsers;

    size_t idle_users = 0;

    // move users
    for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
        RUser* u = it->second;

        u->logic(t, dt);

        //deselect user if fading out from inactivity
        if(u->isFading() && selectedUser == u) {
            selectUser(0);
        }

        if(u->isInactive()) {
            inactiveUsers.push_back(u);
        }

        if(u->isIdle()) {
            idle_users++;
        } else {
            //if nothing is selected, and this user is active and this user is the specified user to follow, select them
            if(selectedUser == 0 && selectedFile == 0) {
                for(std::vector<std::string>::iterator ui = gGourceSettings.follow_users.begin(); ui != gGourceSettings.follow_users.end(); ui++) {
                    std::string follow = *ui;

                    if(follow.size() && u->getName() == follow) {
                        selectUser(u);
                    }
                }
            }
        }
    }

    if(users.empty() && stop_position_reached) {
        appFinished = true;
    }

    //nothing is moving so increment idle
    if(idle_users==users.size()) {
        idle_time += dt;
    } else {
        idle_time = 0;
    }

    // delete inactive users
    for(std::vector<RUser*>::iterator it = inactiveUsers.begin(); it != inactiveUsers.end(); it++) {
        deleteUser(*it);
    }
}

void Gource::interactDirs() {

    // update quad tree
    Bounds2D quadtreebounds = dir_bounds;

    quadtreebounds.min -= vec2(1.0f, 1.0f);
    quadtreebounds.max += vec2(1.0f, 1.0f);

    update_dir_tree_time = SDL_GetTicks();

    if(dirNodeTree !=0) delete dirNodeTree;

    int max_depth = 1;

    //dont use deep quad tree initially when all the nodes are in one place
    if(dir_bounds.area() > 10000.0) {
        max_depth = gGourceMaxQuadTreeDepth;
    }

    dirNodeTree = new QuadTree(quadtreebounds, max_depth, 1);

    //apply forces with other directories
    for(std::map<std::string,RDirNode*>::iterator it = gGourceDirMap.begin(); it!=gGourceDirMap.end(); it++) {
        RDirNode* node = it->second;

        if(!node->empty()) {
            dirNodeTree->addItem(node);
        }
    }

    update_dir_tree_time = SDL_GetTicks() - update_dir_tree_time;
}

void Gource::updateDirs(float dt) {
    root->applyForces(*dirNodeTree);
    root->logic(dt);
}

void Gource::updateTime(time_t display_time) {

    if(display_time == 0) {
        displaydate = "";
        return;
    }

    //display date
    char datestr[256];
    struct tm* timeinfo = localtime ( &display_time );

    strftime(datestr, 256, gGourceSettings.date_format.c_str(), timeinfo);
    displaydate = datestr;

    //avoid wobbling by only moving font if change is sufficient
    int date_offset = (int) fontmedium.getWidth(displaydate) * 0.5;
    if(abs(date_x_offset - date_offset) > 5) date_x_offset = date_offset;
}

void Gource::updateCamera(float dt) {

    //camera tracking

    bool auto_rotate = !manual_rotate && !gGourceSettings.disable_auto_rotate;


    if(manual_camera) {

        if(glm::length2(cursor_move) > 0.0f) {

            float cam_rate = ( -camera.getPos().z ) / ( 5000.0f );

            vec3 cam_pos = camera.getPos();

            vec2 cursor_delta = cursor_move * cam_rate * 10.0f;

            cam_pos.x += cursor_delta.x;
            cam_pos.y += cursor_delta.y;

            camera.setPos(cam_pos, true);
            camera.stop();

            auto_rotate = false;

            cursor_move = vec2(0.0f, 0.0f);
        }

    } else {

        Bounds2D cambounds;

        if(track_users && (selectedFile !=0 || selectedUser !=0)) {
            Bounds2D focusbounds;

            if(selectedUser !=0) focusbounds.update(selectedUser->getPos());
            if(selectedFile !=0) focusbounds.update(selectedFile->getAbsolutePos());

            cambounds = focusbounds;
        } else {
            if(track_users && idle_time==0) cambounds = active_user_bounds;
            else cambounds = dir_bounds;
        }

        camera.adjust(cambounds, !manual_zoom);
    }

    camera.logic(dt);

    //automatically rotate camera
    if(auto_rotate) {

        if(rotation_remaining_angle > 0.0f) {

            //rotation through 90 degrees, speed peaks at half way
            float angle_rate = std::max(dt, (float) (1.0f - fabs((rotation_remaining_angle / 90.0f) - 0.5) * 2.0f)) * dt;

            rotate_angle = std::min(rotation_remaining_angle, 90.0f * angle_rate);
            rotation_remaining_angle -= rotate_angle;

            rotate_angle *= DEGREES_TO_RADIANS;

        } else if(!cursor.rightButtonPressed() && dir_bounds.area() > 10000.0f) {

            float aspect_ratio = display.width / (float) display.height;

            float bounds_ratio = (aspect_ratio > 1.0f) ? dir_bounds.width() / dir_bounds.height() : dir_bounds.height() / dir_bounds.width();

            if(bounds_ratio < 0.67f) {
                rotation_remaining_angle = 90.0f;
            }
        }
    } else {
        rotation_remaining_angle = 0.0f;
    }
}

//change the string hashing seed and recolour files and users
void Gource::changeColours() {

    gStringHashSeed = (rand() % 10000) + 1;

    for(std::map<std::string,RUser*>::iterator it = users.begin(); it != users.end(); it++) {
        it->second->colourize();
    }

    for(std::map<std::string,RFile*>::iterator it = files.begin(); it != files.end(); it++) {
        it->second->colourize();
    }

    file_key.colourize();
}

void Gource::logic(float t, float dt) {

    if(gGourceSettings.shutdown && logmill->isFinished()) {
        appFinished=true;
        return;
    }

    if(message_timer>0.0f) message_timer -= dt;
    if(splash>0.0f)        splash -= dt;

    //init log file
    if(commitlog == 0) {

        if(!logmill->isFinished()) return;

        commitlog = logmill->getLog();

        std::string error = logmill->getError();

        if(!commitlog) {

            if(!error.empty()) {
                throw SDLAppException(error);
            } else {

                if(frameExporter!=0) frameExporter->stop();

                SDL_Quit();

                SDLAppException exception("");
                exception.setShowHelp(true);

                throw exception;
            }
        }

        buildTimelineIndex();

        if(gGourceSettings.start_position>0.0) {
            seekTo(gGourceSettings.start_position);
        }
    }

    file_key.logic(dt);

    slider.logic(dt);

    bool right = false;
    bool left  = false;
    bool up    = false;
    bool down  = false;

#if SDL_VERSION_ATLEAST(2,0,0)
    const Uint8 *keystate = SDL_GetKeyboardState(0);

    right = keystate[SDL_SCANCODE_RIGHT];
    left  = keystate[SDL_SCANCODE_LEFT];
    up    = keystate[SDL_SCANCODE_UP];
    down  = keystate[SDL_SCANCODE_DOWN];
#else
    Uint8 *keystate = SDL_GetKeyState(0);

    right = keystate[SDLK_RIGHT];
    left  = keystate[SDLK_LEFT];
    up    = keystate[SDLK_UP];
    down  = keystate[SDLK_DOWN];
#endif

    if(right) {
        cursor_move.x = 10.0;
        manual_camera = true;
    }

    if(left) {
        cursor_move.x = -10.0;
        manual_camera = true;
    }

    if(up) {
        cursor_move.y = -10.0;
        manual_camera = true;
    }

    if(down) {
        cursor_move.y = 10.0;
        manual_camera = true;
    }

    //apply rotation
    if(rotate_angle != 0.0f) {

        float s = sinf(rotate_angle);
        float c = cosf(rotate_angle);

        if(manual_rotate) {
            // rotate around camera position if manual
            vec2 centre = vec2(camera.getPos());

            root->rotate(s, c, centre);

            for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
                RUser* user = it->second;

                vec2 rotated_user_pos = rotate_vec2(user->getPos() - centre, s, c) + centre;
                user->setPos(rotated_user_pos);
            }
        } else {
            root->rotate(s, c);

            for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
                RUser* user = it->second;

                vec2 rotated_user_pos = rotate_vec2(user->getPos(), s, c);
                user->setPos(rotated_user_pos);
            }

        }

        rotate_angle = 0.0f;
    }

    if(recolour) {
        changeColours();
        recolour = false;
    }

    //still want to update camera while paused
    if(paused) {
        updateBounds();
        interactUsers();
        interactDirs();
        updateCamera(dt);
        return;
    }

    // get more entries
    if(commitqueue.empty()) {
        readLog();
    }

    //loop in attempt to find commits
    if(!seekReplay && gGourceSettings.loop && commitqueue.empty() && commitlog->isSeekable()) {
        if(idle_time >= gGourceSettings.loop_delay_seconds) {
            first_read=true;
            seekTo(0.0);
            readLog();
        }
    }

    if(currtime==0 && !commitqueue.empty()) {
        currtime   = lasttime = commitqueue[0].timestamp;
        subseconds = 0.0;

        loadCaptions();
    }

    //set current time
    float time_inc = seekReplay ? 0.0f : (dt * 86400.0 * gGourceSettings.days_per_second);
    int seconds    = (int) time_inc;

    subseconds += time_inc - ((float) seconds);

    if(subseconds >= 1.0) {
        currtime   += (int) subseconds;
        subseconds -= (int) subseconds;
    }

    currtime += seconds;
    if(!seekReplay &&
    rangeEnd > 0 &&
    currtime >= rangeEnd) {

        currtime = rangeEnd;
        subseconds = 0.0f;
    }
    // delete files
    for(std::vector<RFile*>::iterator it = gGourceRemovedFiles.begin(); it != gGourceRemovedFiles.end(); it++) {
        deleteFile(*it);
    }

    gGourceRemovedFiles.clear();


    //add commits up until the current time
    while(!commitqueue.empty()) {

        RCommit commit = commitqueue.front();

        //auto skip ahead, unless stop_position_reached
        if(!seekReplay && gGourceSettings.auto_skip_seconds>=0.0 && idle_time >= gGourceSettings.auto_skip_seconds && !stop_position_reached) {
            if(rangeEnd > 0 &&
            commit.timestamp > rangeEnd) {

                currtime = rangeEnd;

            } else {

                currtime = lasttime = commit.timestamp;
            }

            idle_time = 0.0f;
        }
        if(rangeEnd > 0 &&
        commit.timestamp > rangeEnd)
            break;
        if(commit.timestamp > currtime) break;

        processCommit(commit, t);

        if(gGourceSettings.no_time_travel) {
            if(commit.timestamp > lasttime) {
                lasttime = commit.timestamp;
            }

        } else {
            // allow for non linear time lines
            if(lasttime > commit.timestamp) {
                currtime = commit.timestamp;
            }
            lasttime = commit.timestamp;
        }

        subseconds = 0.0;

        commitqueue.pop_front();
    }

    // GTR-TIMELINE-2026-v1: el replay termina cuando ya no quedan commits
    // <= fecha solicitada. Los commits posteriores quedan en cola para la
    // reproduccion normal y el estado reconstruido no se descarta.
    if(seekReplay && ((commitlog->isFinished() && commitqueue.empty()) ||
                  (!commitqueue.empty() && commitqueue.front().timestamp > seekReplayTarget))) {

        seekReplay = false;
        currtime = lasttime = seekReplayTarget;
        subseconds = 0.0;

        // Seleccionar el issue cuando el grafo este listo.
        completeIssueSelection();
    }

    if(!seekReplay &&
    rangeEnd > 0 &&
    currtime >= rangeEnd &&
    (
        (!commitqueue.empty() &&
            commitqueue.front().timestamp > rangeEnd)
        ||
        (commitqueue.empty() &&
            (commitlog->isFinished() ||
            stop_position_reached))
    )) {

        currtime = rangeEnd;
        lasttime = rangeEnd;

        subseconds = 0.0f;

        rangeFinished = true;
        paused = true;

        updateTime(rangeEnd);
    }
    // La barra no debe invadir el panel derecho de trazabilidad.
    slider.setRightMargin((float)std::min(390, display.width / 3) + 15.0f);
    slider.resize();

    float caption_height  = fontcaption.getMaxHeight();
    float caption_start_y = canSeek() ? slider.getBounds().min.y - 35.0f : display.height - fontmedium.getMaxHeight() - 20.0f;

    if(!gGourceSettings.title.empty()) {
        caption_start_y = glm::min( caption_start_y, display.height - 20.0f - fontmedium.getMaxHeight() );
    }

    caption_start_y = glm::floor(caption_start_y);

    if(reloaded) {
        // reposition active captions
        float y = caption_start_y;

        for(RCaption* cap : active_captions) {

            int caption_offset_x = gGourceSettings.caption_offset;

            // centre
            if(caption_offset_x == 0) {
                caption_offset_x = (display.width / 2) - (fontcaption.getWidth(cap->getCaption()) / 2);
            } else if(caption_offset_x < 0) {
                caption_offset_x = display.width + caption_offset_x - fontcaption.getWidth(cap->getCaption());
            }

            cap->setPos(vec2(caption_offset_x, y));
            y -= caption_height;
        }

        reloaded = false;
    }

    while(captions.size() > 0) {
        RCaption* caption = captions.front();

        if(caption->timestamp > currtime) break;

        float y = caption_start_y;

        while(1) {

            bool found = false;

            for(RCaption* cap : active_captions) {

                if(cap->getPos().y == y) {
                    found = true;
                    break;
                }
            }

            if(!found) break;

            y -= caption_height;
        }

        int caption_offset_x = gGourceSettings.caption_offset;

        // centre
        if(caption_offset_x == 0) {
            caption_offset_x = (display.width / 2) - (fontcaption.getWidth(caption->getCaption()) / 2);
        } else if(caption_offset_x < 0) {
            caption_offset_x = display.width + caption_offset_x - fontcaption.getWidth(caption->getCaption());
        }

        caption->setPos(vec2(caption_offset_x, y));

        captions.pop_front();
        active_captions.push_back(caption);
    }

    for(std::list<RCaption*>::iterator it = active_captions.begin(); it!=active_captions.end();) {
         RCaption* caption = *it;

         caption->logic(dt);

         if(caption->isFinished()) {
             it = active_captions.erase(it);
             delete caption;
             continue;
         }

         it++;
    }

    //reset loop counters
    gGourceUserInnerLoops = 0;
    gGourceDirNodeInnerLoops = 0;
    gGourceFileInnerLoops = 0;

    updateBounds();

    interactUsers();
    updateUsers(t, dt);

    interactDirs();
    updateDirs(dt);

    updateCamera(dt);

    updateTime(!commitqueue.empty() ? currtime : lasttime);
}

void Gource::mousetrace(float dt) {

    if(canSeek() &&
    !gGourceSettings.hide_progress &&
    slider.hitButton(mousepos) !=
        PositionSlider::BUTTON_NONE) {

        return;
    }

    if(timelineDragging)
        return;

    if(canSeek() &&
    !gGourceSettings.hide_progress &&
    slider.getBounds().contains(mousepos)) {

        return;
    }

    vec3 cam_pos = camera.getPos();

    // Debe coincidir con el ancho del panel en Gource::draw()
    const int tracePanelWidth = std::min(390, display.width / 3);
    const int sceneWidth = display.width - tracePanelWidth;

    // Evitar interacciones dentro del panel
    if (mousepos.x >= sceneWidth) {
        if (mouseclicked) handleTracePanelClick();


        if (hoverFile != 0) {
            hoverFile->setMouseOver(false);
            hoverFile = 0;
        }

        if (hoverUser != 0) {
            hoverUser->setMouseOver(false);
            hoverUser = 0;
        }

        return;
    }

    // Coordenadas normalizadas del viewport izquierdo
    const float normalizedX =
        (2.0f * mousepos.x / (float)sceneWidth) - 1.0f;

    const float normalizedY =
        1.0f - (2.0f * mousepos.y / (float)display.height);

    // Relacion de aspecto de la zona del arbol
    const float aspect =
        (float)sceneWidth / (float)display.height;

    // Distancia y campo de vision de la camara
    const float distance = -cam_pos.z;

    const float halfFov =
        camera.getFOV() * 0.5f * 3.14159265f / 180.0f;

    const float scale = tanf(halfFov);

    // Posicion del mouse en coordenadas del mundo
    vec2 projected_mouse(
        cam_pos.x + normalizedX * distance * scale * aspect,
        cam_pos.y - normalizedY * distance * scale
    );

    //find user/file under mouse

    RFile* fileSelection = 0;
    RUser* userSelection = 0;

    if(!gGourceSettings.hide_users) {

        std::set<QuadItem*> userset;

        userTree->getItemsAt(userset, projected_mouse);

        for(std::set<QuadItem*>::iterator it = userset.begin(); it != userset.end(); it++) {
            RUser* user = (RUser*) *it;
            if(!user->isFading() && user->quadItemBounds.contains(projected_mouse)) {
                userSelection = user;
                break;
            }
        }

    }

    if(!userSelection && !gGourceSettings.hide_files) {

        std::set<QuadItem*> dirset;

        dirNodeTree->getItemsAt(dirset, projected_mouse);

        for(std::set<QuadItem*>::iterator it = dirset.begin(); it != dirset.end(); it++) {

            RDirNode* dir = (RDirNode*) *it;

            const std::list<RFile*>* files = dir->getFiles();

            for(std::list<RFile*>::const_iterator fi = files->begin(); fi != files->end(); fi++) {

                RFile* file = *fi;

                if(!file->isHidden() && file->overlaps(projected_mouse)) {
                    fileSelection = file;
                    break;
                }
            }
        }
    }

    // is over a file
    if(fileSelection != 0) {
        // un hover a user
        if(hoverUser != 0) {
            hoverUser->setMouseOver(false);
            hoverUser = 0;
        }

        if(fileSelection != hoverFile) {
            //deselect previous selection
            if(hoverFile !=0) hoverFile->setMouseOver(false);

            //select new
            fileSelection->setMouseOver(true);
            hoverFile = fileSelection;
        }

    // is over a user
    } else if(userSelection != 0) {
        // un hover a file
        if(hoverFile != 0) {
            hoverFile->setMouseOver(false);
            hoverFile = 0;
        }

        if(userSelection != hoverUser) {
            //deselect previous selection
            if(hoverUser !=0) hoverUser->setMouseOver(false);

            //select new
            userSelection->setMouseOver(true);
            hoverUser = userSelection;
        }
    } else {
        if(hoverFile!=0) hoverFile->setMouseOver(false);
        if(hoverUser!=0) hoverUser->setMouseOver(false);
        hoverFile=0;
        hoverUser=0;
    }

    if(mouseclicked) {

        if(hoverUser!=0) {
            camera.lockOn(false);
            selectUser(hoverUser);
        } else if(hoverFile!=0) {
            camera.lockOn(false);
            selectFile(hoverFile);
        } else {
            selectBackground();
        }
    }

    //fprintf(stderr, "end trace\n");
}

void Gource::loadingScreen() {
    if(!gGourceDrawBackground) return;
    display.mode2D();

    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);

    glColor4f(1.0, 1.0, 1.0, 1.0);

    const char* progress = "";

    switch(int(runtime*3.0f)%4) {
        case 0:
            progress = "";
            break;
        case 1:
            progress = ".";
            break;
        case 2:
            progress = "..";
            break;
        case 3:
            progress = "...";
            break;
    }

    const char* action = !gGourceSettings.shutdown ? "Reading Log" : "Aborting";

    int width = font.getWidth(action);
    font.setColour(vec4(1.0f));
    font.print(display.width/2 - width/2, display.height/2 - 10, "%s%s", action, progress);
}

static int gtrIssueNumberFromPath(const std::string& path) {
    const std::string::size_type slash = path.find_last_of('/');
    const std::string name = slash == std::string::npos ? path : path.substr(slash+1);
    const std::string::size_type pos = name.find_last_of('_');
    if(pos == std::string::npos) return 0;
    return std::atoi(name.c_str() + pos + 1);
}

void Gource::loadIssueLifetimes() {

    const std::string filename =
        "issue_lifecycle.csv";

    std::ifstream file(filename.c_str());

    if (!file.is_open()) {
        printf("[GANTT] No se pudo abrir el CSV\n");
        return;
    }

    issueLifetimes.clear();

    std::string line;

    // Saltar encabezado
    std::getline(file, line);

    while (std::getline(file, line)) {

        if (line.empty()) continue;

        std::stringstream ss(line);

        std::string path;
        std::string opened;
        std::string closed;
        std::string kind;

        if (!std::getline(ss, path, ',')) continue;
        if (!std::getline(ss, opened, ',')) continue;
        if (!std::getline(ss, closed, ',')) continue;
        if (!std::getline(ss, kind)) continue;

        IssueLifetime issue;

        issue.path = path;
        issue.opened = std::atoll(opened.c_str());
        issue.closed = closed.empty()
                     ? -1LL
                     : std::atoll(closed.c_str());

        issue.kind = kind;
        issue.number = gtrIssueNumberFromPath(path);

        issueLifetimes.push_back(issue);
    }

    printf("[GANTT] %d issues cargadas\n",
           (int)issueLifetimes.size());
    fflush(stdout);
}

void Gource::loadTraceMetadata(const std::string& filename) {
    std::ifstream file(filename.c_str());

    if (!file.is_open()) {
        fprintf(stderr,
                "No se pudo abrir: %s\n",
                filename.c_str());
        return;
    }

    traceLinks.clear();

    std::string line;
    std::getline(file, line); // Encabezado CSV

    int count = 0;

    while (std::getline(file, line)) {
        std::stringstream ss(line);

        std::string path;
        std::string issue;
        TraceLink link;

        std::getline(ss, path, ',');
        std::getline(ss, issue, ',');
        std::getline(ss, link.sha, ',');
        std::getline(ss, link.tier, ',');
        std::getline(ss, link.reason, ',');
        std::getline(ss, link.score, ',');

        if (path.empty() || link.sha.empty())
            continue;

        traceLinks[path].push_back(link);
        count++;
    }

    fprintf(stderr,
            "Gource-Trace: %d relaciones cargadas\n",
            count);
}
// GTR-FORMAS-LEYENDA-v1: forma = tipo de issue, color = metodo de trazabilidad.
// 0 = BUG (circulo), 1 = FEATURE (cuadrado), 2 = ISSUE (rombo).
static int gtrIssueTypeFromPath(const std::string& path) {
    const std::string::size_type slash = path.find_last_of('/');
    const std::string name = slash == std::string::npos ? path : path.substr(slash+1);
    if(name.compare(0,4,"BUG_") == 0) return 0;
    if(name.compare(0,8,"FEATURE_") == 0) return 1;
    if(name.compare(0,5,"FEAT_") == 0) return 1; // datos anteriores a la normalizacion
    return 2;
}

// GTR-NORMALIZAR-2026: muestra FEATURE aunque el dato antiguo use FEAT.
static std::string gtrDisplayIssueName(std::string name) {
    const std::string::size_type slash = name.find_last_of('/');
    const std::string::size_type start = (slash == std::string::npos) ? 0 : slash + 1;
    if(name.compare(start, 5, "FEAT_") == 0)
        name.insert(start + 4, "URE");
    return name;
}

// GTR-NORMALIZAR-2026: etiqueta visible del metodo de enlace.
static std::string gtrTierLabel(const std::string& tier) {
    if(tier == "explicit") return "Explicito";
    if(tier == "pr") return "PR";
    if(tier == "heuristic" || tier == "lsa") return "LSA";
    if(tier == "none") return "Sin enlace";
    return tier;
}

static void gtrDrawIssueSymbol(int shape, float cx, float cy, float radius,
                               const vec3& color, float alpha,
                               bool filled, float z, bool outline=false) {
        // Uniformizar la superficie visual de las figuras.
    if(shape == 1) {
        radius *= 0.8862f; // Cuadrado
    } else if(shape == 2) {
        radius *= 1.2533f; // Rombo
    }
    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(color.x,color.y,color.z,alpha);
    if(!filled) glLineWidth(1.8f);
    glBegin(filled ? GL_TRIANGLE_FAN : GL_LINE_LOOP);
    if(filled) glVertex3f(cx,cy,z);
    const int n = shape == 0 ? 32 : 4;
    for(int i=0; i<n+(filled?1:0); ++i) {
        const int k=i%n;
        float dx=0.0f, dy=0.0f;
        if(shape==0) {
            const float a=6.2831853f*(float)k/(float)n;
            dx=cosf(a); dy=sinf(a);
        } else if(shape==1) {
            // Cuadrado
            dx=(k==0 || k==1) ? 1.0f : -1.0f;
            dy=(k==0 || k==3) ? -1.0f : 1.0f;
        } else {
            // Rombo
            if(k==0) dy=-1.0f;
            else if(k==1) dx=1.0f;
            else if(k==2) dy=1.0f;
            else dx=-1.0f;
        }
        glVertex3f(cx+radius*dx,cy+radius*dy,z);
    }
    glEnd();

    if(outline) {
        // Borde claro y fino: solo para las figuras de la escena.
        glColor4f(0.96f,0.98f,1.0f,0.95f);
        glLineWidth(1.0f);
        glBegin(GL_LINE_LOOP);
        const float r = radius + 0.7f;
        for(int i=0; i<n; ++i) {
            const int k=i;
            float dx=0.0f, dy=0.0f;
            if(shape==0) {
                const float a=6.2831853f*(float)k/(float)n;
                dx=cosf(a); dy=sinf(a);
            } else if(shape==1) {
                dx=(k==0 || k==1) ? 1.0f : -1.0f;
                dy=(k==0 || k==3) ? -1.0f : 1.0f;
            } else {
                if(k==0) dy=-1.0f;
                else if(k==1) dx=1.0f;
                else if(k==2) dy=1.0f;
                else dx=-1.0f;
            }
            glVertex3f(cx+r*dx,cy+r*dy,z+0.002f);
        }
        glEnd();
    }
    glPopAttrib();
}

// GTR-LEYENDA-RECT-2026: muestra rectangular para la leyenda.
// Se usa un rectangulo (no un circulo) para no confundirlo con los nodos
// circulares de archivo ni con las formas de issue del panel derecho.
static void gtrDrawLegendSwatch(float x, float y, float w, float h,
                                const vec3& color, float alpha) {
    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glColor4f(color.x,color.y,color.z,alpha);
    glBegin(GL_QUADS);
        glVertex2f(x,   y);
        glVertex2f(x+w, y);
        glVertex2f(x+w, y+h);
        glVertex2f(x,   y+h);
    glEnd();

    // Borde claro para que el rectangulo se lea sobre el fondo oscuro.
    glColor4f(0.96f,0.98f,1.0f,0.90f);
    glLineWidth(1.0f);
    glBegin(GL_LINE_LOOP);
        glVertex2f(x,   y);
        glVertex2f(x+w, y);
        glVertex2f(x+w, y+h);
        glVertex2f(x,   y+h);
    glEnd();

    glPopAttrib();
}

void Gource::drawTraceLegend() {
    const float x=28.0f, y=140.0f;
    font.setColour(vec4(0.92f,0.95f,0.98f,1.0f));
    font.print(x,y,"%s","LEYENDA DE COLORES");

    // El color identifica la relacion; los archivos normales son neutros.
    const char* labels[] = {
        "Archivo normal", "Enlace explicito", "Enlace por PR",
        "LSA", "Sin referencias"
    };
    const vec3 colors[] = {
        vec3(0.671f,0.706f,0.773f), // archivo: #ABB4C5
        vec3(0.298f,0.788f,0.584f), // explicito: #4CC995
        vec3(0.412f,0.651f,0.961f), // PR: #69A6F5
        vec3(0.914f,0.675f,0.329f), // heuristica: #E9AC54
        vec3(0.902f,0.420f,0.439f)  // sin enlace: #E66B70
    };
    for(int i=0;i<5;++i) {
        const float yy=y+60.0f+25.0f*i;
        gtrDrawLegendSwatch(x, yy+0.5f, 14.0f, 9.0f, colors[i], 1.0f);
        font.setColour(vec4(0.86f,0.90f,0.96f,1.0f));
        font.print(x+24.0f,yy-4.0f,"%s",labels[i]);
    }

}




// Ciclo de vida de los issues
struct IssueLifetime {
    std::string path;
    long long opened;
    long long closed;
    std::string kind;
};

std::vector<IssueLifetime> issueLifetimes;

void loadIssueLifetimes();
void drawActiveIssuesGantt();


void Gource::drawTracePanelBackground() {

    const float panelWidth =
        (float)std::min(390, display.width / 3);

    const float left = display.width - panelWidth;

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_TEXTURE_2D);

    // Fondo del panel derecho.
    glColor4f(0.08f, 0.09f, 0.12f, 1.0f);

    glBegin(GL_QUADS);
        glVertex2f(left, 0.0f);
        glVertex2f(display.width, 0.0f);
        glVertex2f(display.width, display.height);
        glVertex2f(left, display.height);
    glEnd();

    // Buscador permanente de issues.
    const float bx = left + 20.0f;
    const float by = 22.0f;
    const float bw = panelWidth - 40.0f;
    const float bh = 32.0f;

    const bool hover =
        mousepos.x >= bx &&
        mousepos.x <= bx + bw &&
        mousepos.y >= by &&
        mousepos.y <= by + bh;

    if(hover)
        glColor4f(0.16f, 0.23f, 0.25f, 1.0f);
    else
        glColor4f(0.12f, 0.15f, 0.19f, 1.0f);

    glBegin(GL_QUADS);
        glVertex2f(bx, by);
        glVertex2f(bx + bw, by);
        glVertex2f(bx + bw, by + bh);
        glVertex2f(bx, by + bh);
    glEnd();

    // Borde del buscador.
    glColor4f(0.32f, 0.40f, 0.45f, 1.0f);

    glBegin(GL_LINE_LOOP);
        glVertex2f(bx, by);
        glVertex2f(bx + bw, by);
        glVertex2f(bx + bw, by + bh);
        glVertex2f(bx, by + bh);
    glEnd();

    // Icono de lupa.
    const float cx = bx + 15.0f;
    const float cy = by + 14.0f;
    const float r = 5.0f;

    glColor4f(0.75f, 0.82f, 0.86f, 1.0f);

    glBegin(GL_LINE_LOOP);
        for(int i = 0; i < 24; ++i) {
            float a = i * 6.2831853f / 24.0f;
            glVertex2f(
                cx + cosf(a) * r,
                cy + sinf(a) * r
            );
        }
    glEnd();

    glBegin(GL_LINES);
        glVertex2f(cx + 4.0f, cy + 4.0f);
        glVertex2f(cx + 9.0f, cy + 9.0f);
    glEnd();

    glEnable(GL_TEXTURE_2D);

    font.setColour(vec4(
        0.85f, 0.89f, 0.92f, 1.0f
    ));

    font.draw(
        bx + 32.0f,
        by + 9.0f,
        "Buscar issue por ID"
    );

    font.setColour(vec4(
        0.55f, 0.60f, 0.65f, 1.0f
    ));

    font.draw(
        bx + bw - 28.0f,
        by + 9.0f,
        "F7"
    );

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}


static std::string gtrFormatLifetime(long long seconds) {
    if(seconds < 0) seconds = 0;

    const long long minute = 60LL;
    const long long hour   = 60LL * minute;
    const long long day    = 24LL * hour;
    const long long month  = 30LL * day;
    const long long year   = 365LL * day;

    char buf[64];

    if(seconds >= year) {
        const long long years = seconds / year;
        const long long months = (seconds % year) / month;

        if(months > 0)
            std::snprintf(buf, sizeof(buf), "%llda %lldm", years, months);
        else
            std::snprintf(buf, sizeof(buf), "%llda", years);

    } else if(seconds >= month) {
        const long long months = seconds / month;
        const long long days = (seconds % month) / day;

        if(days > 0)
            std::snprintf(buf, sizeof(buf), "%lldm %lldd", months, days);
        else
            std::snprintf(buf, sizeof(buf), "%lldm", months);

    } else if(seconds >= day) {
        const long long days = seconds / day;
        const long long hours = (seconds % day) / hour;

        if(hours > 0)
            std::snprintf(buf, sizeof(buf), "%lldd %lldh", days, hours);
        else
            std::snprintf(buf, sizeof(buf), "%lldd", days);

    } else if(seconds >= hour) {
        const long long hours = seconds / hour;
        const long long mins = (seconds % hour) / minute;

        if(mins > 0)
            std::snprintf(buf, sizeof(buf), "%lldh %lldm", hours, mins);
        else
            std::snprintf(buf, sizeof(buf), "%lldh", hours);

    } else {
        std::snprintf(buf, sizeof(buf), "%lldm", seconds / minute);
    }

    return std::string(buf);
}


void Gource::drawActiveIssuesGantt() {
    const long long now = !commitqueue.empty()
        ? (long long)currtime : (long long)lasttime;
    if(now <= 0) return;

    // GTR-GANTT-30D-v1: ventana movil segun fecha simulada.
    const long long windowStart = now - 30LL * 86400LL;
    int totalOpen = 0;
    std::vector<const IssueLifetime*> active;
    for(size_t i=0; i<issueLifetimes.size(); ++i) {

        const IssueLifetime& q = issueLifetimes[i];

        // Mostrar issues creados dentro del intervalo.
        if(timelineIndexReady &&
        (q.opened < (long long)rangeStart ||
            q.opened > (long long)rangeEnd)) {
            continue;
        }

        if(q.opened <= now &&
        (q.closed < 0 || now < q.closed)) {

            ++totalOpen;

            if(!ganttRecentOnly || q.opened >= windowStart)
                active.push_back(&q);
        }
    }
    // Mas antiguas primero: siempre se puede recorrer la lista completa.
    std::sort(active.begin(), active.end(),
        [](const IssueLifetime* a, const IssueLifetime* b) {
            if(a->opened != b->opened) return a->opened < b->opened;
            return a->path < b->path;
        });
    const float panelWidth = (float)std::min(390, display.width / 3);
    const float x = display.width-panelWidth+20.0f;
    const bool detail = selectedFile != 0 && selectedFile->fullpath.size() >= 6 &&
        selectedFile->fullpath.compare(selectedFile->fullpath.size()-6, 6, ".issue") == 0;
    const float y = detail ? 395.0f : 100.0f;
    const float firstRowY = y + 87.0f;
    const float rowHeight = 27.0f;
    const float barLeft = x+130.0f;
    const float barRightLimit = display.width-22.0f;
    // Reservar una columna a la derecha para el tiempo de vida exacto.
    const float lifetimeCol = (barRightLimit - barLeft > 150.0f) ? 64.0f : 0.0f;
    const float barRight = barRightLimit - lifetimeCol;
    const float barWidth = std::max(10.0f, barRight-barLeft);

    font.setColour(vec4(1.0f));
    font.print(x, y, "%s", ganttRecentOnly ? "ISSUES RECIENTES (30D)" : "ISSUES ABIERTOS");
    if(ganttRecentOnly)
        font.print(x, y+27.0f, "%d issues recientes / %d issues abiertos", (int)active.size(), totalOpen);
    else
        font.print(x, y+27.0f, "Issues abiertos: %d", totalOpen);
    font.setColour(vec4(0.66f,0.72f,0.80f,1.0f));
    font.print(barLeft, y+52.0f, "%s", "-30 dias");
    font.print(barRight-26.0f, y+52.0f, "%s", "Hoy");

    const int capacity = std::max(0,(int)((display.height-firstRowY-38.0f)/rowHeight));
    const int total = (int)active.size();
    const int shown = std::min(total,capacity);
    ganttScroll = std::max(0,std::min(ganttScroll,std::max(0,total-shown)));
    const long long window=30LL*86400LL;

    for(int row=0; row<shown; ++row) {
        const IssueLifetime& q = *active[ganttScroll+row];
        const float yy=firstRowY+row*rowHeight;
        std::string name=q.path;
        const std::string::size_type slash=name.find_last_of('/');
        if(slash != std::string::npos) name=name.substr(slash+1);
        if(name.size()>=6 && name.substr(name.size()-6)==".issue") name.erase(name.size()-6);
        name = gtrDisplayIssueName(name);
        if(name.size()>16) name=name.substr(0,15)+"...";
        const vec3 col=traceIssueColour(q.path);
        // Vida transcurrida hasta el instante simulado actual (coincide con la barra).
        const std::string lifetime = gtrFormatLifetime(now - q.opened);

        const long long t0=std::max(q.opened,windowStart);
        float frac=(float)(t0-windowStart)/(float)window;
        frac=std::max(0.0f,std::min(1.0f,frac));
        const float startX=std::min(barLeft+frac*barWidth,barRight-3.0f);

        glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT);
        glDisable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(col.r,col.g,col.b,0.90f);
        glBegin(GL_QUADS);
            glVertex2f(startX,yy);
            glVertex2f(barRight,yy);
            glVertex2f(barRight,yy+13.0f);
            glVertex2f(startX,yy+13.0f);
        glEnd();
        glPopAttrib();

        std::string selPath=q.path;
        while(!selPath.empty() && selPath[0]=='/') selPath.erase(0,1);
        bool selected=false;
        if(selectedFile != 0) {
            std::string pp=selectedFile->fullpath;
            while(!pp.empty() && pp[0]=='/') pp.erase(0,1);
            selected=(pp==selPath);
        }
        font.setColour(selected?vec4(0.753f,0.518f,0.988f,1.0f):vec4(col,1.0f));
        // Simbolos del panel derecho con superficie equivalente.
        const int shape = gtrIssueTypeFromPath(q.path);
        const float symbolRadius = 6.0f;

        gtrDrawIssueSymbol(
            shape,
            x + 7.0f,
            yy + 5.5f,
            symbolRadius,
            col,
            1.0f,
            true,
            0.0f
        );
        font.print(x+20.0f,yy-2.0f,"%s",name.c_str());

        // Tiempo de vida exacto junto a la barra.
        if(lifetimeCol > 0.0f) {
            font.setColour(vec4(0.75f,0.82f,0.90f,1.0f));
            font.print(barRight+6.0f, yy-2.0f, "%s", lifetime.c_str());
        } else {
            const float lifeWidth = font.getWidth(lifetime);
            if(barRight - startX >= lifeWidth + 8.0f) {
                font.setColour(vec4(1.0f,1.0f,1.0f,0.95f));
                font.print(barRight-lifeWidth-4.0f, yy-2.0f, "%s", lifetime.c_str());
            }
        }
    }
    font.setColour(vec4(0.75f,0.80f,0.87f,1.0f));
    if(total>shown) {
        font.print(x,firstRowY+shown*rowHeight+1.0f,
            "%d-%d / %d  |  RePag/AvPag",ganttScroll+1,ganttScroll+shown,total);
    } else {
        font.print(x,firstRowY+shown*rowHeight+1.0f,"%d visibles",total);
    }
    font.setColour(vec4(0.66f,0.72f,0.80f,1.0f));
    font.print(x, firstRowY+shown*rowHeight+19.0f, "%s", "F8: recientes / todas");
    font.setColour(vec4(1.0f));
}



// GTR-UX-PALETA-2026: color del nodo segun el mejor metodo de enlace
vec3 Gource::traceIssueColour(const std::string& fullpath) const {
    std::string p = fullpath;
    while(!p.empty() && p[0] == '/') p.erase(0, 1);
    std::map<std::string, std::vector<TraceLink> >::const_iterator it = traceLinks.find(p);
    if(it == traceLinks.end() || it->second.empty())
        return vec3(0.902f, 0.420f, 0.439f); // #E66B70 sin enlace

    bool hasPR = false;
    bool hasSemantic = false;
    for(size_t k = 0; k < it->second.size(); ++k) {
        const std::string& tier = it->second[k].tier;
        if(tier == "explicit") return vec3(0.298f, 0.788f, 0.584f); // #4CC995
        if(tier == "pr") hasPR = true;
        if(tier == "lsa" || tier == "heuristic") hasSemantic = true;
    }
    if(hasPR) return vec3(0.412f, 0.651f, 0.961f); // #69A6F5
    if(hasSemantic) return vec3(0.914f, 0.675f, 0.329f); // #E9AC54
    return vec3(0.902f, 0.420f, 0.439f);
}

void Gource::drawGrowingIssues() {
    if(gGourceSettings.hide_files) return;

    const long long now = !commitqueue.empty()
        ? (long long)currtime : (long long)lasttime;
    if(now <= 0) return;

    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(2.0f);

    for(size_t i = 0; i < issueLifetimes.size(); ++i) {
        const IssueLifetime& issue = issueLifetimes[i];
        if(now < issue.opened || (issue.closed >= 0 && now >= issue.closed))
            continue;

        // Los nombres en el log no suelen empezar por '/', los del mapa si.
        std::string p = issue.path;
        while(!p.empty() && p[0] == '/') p.erase(0, 1);
        std::map<std::string, RFile*>::const_iterator fi = files.find("/" + p);
        if(fi == files.end()) fi = files.find(p);
        if(fi == files.end() || fi->second == 0 || fi->second->isHidden())
            continue;

        const vec2 pos = fi->second->getAbsolutePos();
        const float age = std::max(0.0f, (float)(now - issue.opened) / 86400.0f);
        const float growth = std::min(1.0f, age / 30.0f);
        const vec3 colour = traceIssueColour(p);
        const bool isSelected = selectedFile != 0 && selectedFile == fi->second;
        const vec3 ring = isSelected ? vec3(0.753f, 0.518f, 0.988f) : colour;

        // Figura base: 1.7x el radio del archivo normal; seleccionada: 2x la figura base.
        const float normalFileRadius = gGourceFileDiameter * 1.05f * 0.5f;
        const float baseIssueRadius = normalFileRadius * 1.3f;
        const float symbolRadius = baseIssueRadius * (isSelected ? 1.5f : 1.0f);
        // Halo: conservar su crecimiento, pero asegurar que quede fuera de la figura.
        const float haloRadius = std::max(symbolRadius + 2.0f,
            gGourceFileDiameter * (0.65f + 0.9f * growth));

        // Representar el TIPO con el simbolo central; no modifica el RFile.
        const int shape=gtrIssueTypeFromPath(issue.path);
        gtrDrawIssueSymbol(
            shape,
            pos.x,
            pos.y,
            symbolRadius,
            colour,
            1.0f,
            true,
            0.0f
        );
        // Halo creciente con la MISMA forma que el issue.
        gtrDrawIssueSymbol(shape,pos.x,pos.y,haloRadius,
                           ring,isSelected ? 0.95f : 0.72f,false,0.06f);
    }
    glPopAttrib();
}


bool Gource::handleTracePanelClick() {
    
    if(!mouseclicked) return false;

    const int panelWidth = std::min(390, display.width / 3);

    if(mousepos.x < display.width - panelWidth)
        return false;

    const float x = display.width - panelWidth + 20.0f;

    // GTR: Buscador permanente de issues.
    const float searchX = x;
    const float searchY = 22.0f;
    const float searchW = panelWidth - 40.0f;
    const float searchH = 32.0f;

    if(mousepos.x >= searchX &&
       mousepos.x <= searchX + searchW &&
       mousepos.y >= searchY &&
       mousepos.y <= searchY + searchH) {

        mouseclicked = false;
        mousedragged = false;
        timelineDragging = false;

        openIssueInput();

        return true;
    }

    // Verificar si existe una issue seleccionada.
    const bool detail = selectedFile != 0 &&
        selectedFile->fullpath.size() >= 6 &&
        selectedFile->fullpath.compare(
            selectedFile->fullpath.size() - 6,
            6,
            ".issue"
        ) == 0;

    // Cerrar detalles: boton textual en esquina superior derecha.
    if(detail && mousepos.x >= display.width - 95.0f &&
       mousepos.y >= 84.0f && mousepos.y <= 112.0f) {

        selectFile(0);
        commitScroll = 0;

        return true;
    }


    const long long now=!commitqueue.empty() ? (long long)currtime : (long long)lasttime;
    if(now<=0) return true;
    // Usar exactamente el mismo filtro temporal que dibuja el Gantt.
    const long long windowStart = now - 30LL * 86400LL;
    std::vector<const IssueLifetime*> active;
    for(size_t i=0;i<issueLifetimes.size();++i) {
        const IssueLifetime& q=issueLifetimes[i];
        if(q.opened<=now && (q.closed<0 || now<q.closed) &&
           (!ganttRecentOnly || q.opened>=windowStart))
            active.push_back(&q);
    }
    std::sort(active.begin(),active.end(),
        [](const IssueLifetime* a,const IssueLifetime* b) {
            if(a->opened != b->opened) return a->opened < b->opened;
            return a->path < b->path;
        });
    const float y=detail ? 395.0f : 100.0f;
    const float firstRowY=y+87.0f;
    const float rowHeight=27.0f;
    const int capacity=std::max(0,(int)((display.height-firstRowY-38.0f)/rowHeight));
    if(capacity<=0 || mousepos.y<firstRowY) return true;
    const int row=(int)((mousepos.y-firstRowY)/rowHeight);
    if(row<0 || row>=capacity) return true;
    const int index=ganttScroll+row;
    if(index<0 || index>=(int)active.size()) return true;
    std::string path=active[index]->path;
    while(!path.empty() && path[0]=='/') path.erase(0,1);

    RFile* item=0;
    std::map<std::string,RFile*>::iterator fi=files.find("/"+path);
    if(fi==files.end()) fi=files.find(path);
    if(fi != files.end()) item=fi->second;
    // Si el mapa no coincide, usar fullpath de los nodos como respaldo.
    if(item==0) {
        for(std::map<std::string,RFile*>::iterator it=files.begin();it!=files.end();++it) {
            if(it->second==0) continue;
            std::string candidate=it->second->fullpath;
            while(!candidate.empty() && candidate[0]=='/') candidate.erase(0,1);
            if(candidate==path) { item=it->second; break; }
        }
    }
    if(item==0) return true;
    if(selectedFile==item) selectFile(0);
    else { selectFile(item); commitScroll=0; }
    return true;
}


// GTR-RELATED-FILES-2026-v1
// Lectura CSV basica con comillas dobles escapadas.
static std::vector<std::string> gtrReadCsvRow(const std::string& line) {
    std::vector<std::string> items;
    std::string field;
    bool quoted=false;
    for(size_t i=0;i<line.size();++i) {
        const char ch=line[i];
        if(ch=='"') {
            if(quoted && i+1<line.size() && line[i+1]=='"') { field+='"'; ++i; }
            else quoted=!quoted;
        } else if(ch==',' && !quoted) {
            items.push_back(field); field.clear();
        } else if(ch!='\r') field+=ch;
    }
    items.push_back(field);
    return items;
}

static std::string gtrNormalizedPath(std::string p) {
    while(!p.empty() && p[0]=='/') p.erase(0,1);
    for(size_t i=0; i<p.size(); ++i) if(p[i]=='\\') p[i]='/';
    return p;
}

void Gource::loadIssueTitles() {
    issueTitles.clear();

    std::ifstream file("issue_titles.csv");
    if(!file.is_open()) {
        printf("[ISSUE] Sin issue_titles.csv; la busqueda mostrara solo ID y fecha\n");
        fflush(stdout);
        return;
    }

    std::string line;
    if(!std::getline(file, line)) return;

    int loaded = 0;
    while(std::getline(file, line)) {
        if(line.empty()) continue;
        std::vector<std::string> row = gtrReadCsvRow(line);
        if(row.size() < 2) continue;

        const int number = std::atoi(row[0].c_str());
        if(number <= 0) continue;

        issueTitles[number] = row[1];
        ++loaded;
    }

    printf("[ISSUE] %d titulos de issues cargados\n", loaded);
    fflush(stdout);
}

void Gource::gtrLoadRelatedFiles(const std::string& csvPath) {
    gtrRelatedFiles.clear();
    std::ifstream file(csvPath.c_str());
    if(!file.is_open()) {
        printf("[GTR] Sin archivo de relaciones: %s\n",csvPath.c_str());
        return;
    }
    std::string line;
    if(!std::getline(file,line)) return;
    int loaded=0;
    while(std::getline(file,line)) {
        if(line.empty()) continue;
        std::vector<std::string> c=gtrReadCsvRow(line);
        if(c.size()<7) continue;
        GTRRelatedFile r;
        const std::string issuePath=gtrNormalizedPath(c[0]);
        r.path=gtrNormalizedPath(c[3]);
        r.sha=c[2];
        r.tier=c[4];
        r.timestamp=std::atoll(c[6].c_str());
        if(issuePath.empty() || r.path.empty() || r.timestamp<=0) continue;
        gtrRelatedFiles[issuePath].push_back(r);
        ++loaded;
    }
    printf("[GTR] %d relaciones issue-archivo cargadas\n",loaded);
}

void Gource::gtrDrawRelatedFileHighlights() {
    if(!gtrFilesTab || !selectedFile || gGourceSettings.hide_files) return;
    const std::string issuePath=gtrNormalizedPath(selectedFile->fullpath);
    if(issuePath.size()<6 || issuePath.substr(issuePath.size()-6)!=".issue") return;
    std::map<std::string,std::vector<GTRRelatedFile> >::const_iterator it=gtrRelatedFiles.find(issuePath);
    if(it==gtrRelatedFiles.end()) return;
    const long long now=!commitqueue.empty() ? (long long)currtime : (long long)lasttime;
    const vec2 from=selectedFile->getAbsolutePos();
    std::set<std::string> seen;
    int highlighted=0;
    int lines=0;
    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    for(size_t i=0;i<it->second.size();++i) {
        const GTRRelatedFile& r=it->second[i];
        if(r.timestamp>now || !seen.insert(r.path).second) continue;
        std::map<std::string,RFile*>::const_iterator f=files.find("/"+r.path);
        if(f==files.end()) f=files.find(r.path);
        if(f==files.end() || !f->second || f->second->isHidden()) continue;
        const vec2 to=f->second->getAbsolutePos();
        if(lines<12) {
            glColor4f(0.753f,0.518f,0.988f,0.35f);
            glLineWidth(1.15f);
            glBegin(GL_LINES);
            glVertex3f(from.x,from.y,0.09f);
            glVertex3f(to.x,to.y,0.09f);
            glEnd();
            ++lines;
        }
        glColor4f(0.753f,0.518f,0.988f,0.95f);
        glLineWidth(2.1f);
        const float radius=gGourceFileDiameter*0.9f;
        glBegin(GL_LINE_LOOP);
        for(int n=0;n<32;++n) {
            float a=6.2831853f*(float)n/32.0f;
            glVertex3f(to.x+radius*cosf(a),to.y+radius*sinf(a),0.1f);
        }
        glEnd();
        if(++highlighted>=60) break;
    }
    glPopAttrib();
}


void Gource::drawTraceIssuePanel() {

    if(selectedFile == 0) return;

    const std::string& path = selectedFile->fullpath;

    if(path.size() < 6 ||
       path.compare(path.size()-6, 6, ".issue") != 0)
        return;

    // ==========================================
    // DISTRIBUCION COMUN PARA AMBAS PESTANAS
    // ==========================================

    const float panelWidth =
        (float)std::min(390, display.width / 3);

    const float x = display.width - panelWidth + 20.0f;
    const float y = 91.0f;

    const float nameY    = y + 30.0f;
    const float dateY    = y + 53.0f;
    const float dividerY = y + 73.0f;
    const float countY   = y + 83.0f;
    const float firstY   = y + 112.0f;
    const float rowHeight = 24.0f;
    const float footerY  = y + 238.0f;

    const std::string creationDate =
        getIssueCreationDate(path);

    // ==========================================
    // ENCABEZADO
    // ==========================================

    font.setColour(vec4(0.92f, 0.95f, 0.99f, 1.0f));

    font.print(x, y, "%s",
        gtrFilesTab
            ? "ARCHIVOS VINCULADOS"
            : "COMMITS VINCULADOS");

    // Boton cerrar
    font.setColour(vec4(0.753f, 0.518f, 0.988f, 1.0f));

    font.print(display.width - 86.0f, y,
        "%s", "[Cerrar]");

    // ==========================================
    // NOMBRE DE LA ISSUE
    // ==========================================

    const std::string::size_type slash =
        path.find_last_of('/');

    const std::string filename =
        slash == std::string::npos
            ? path
            : path.substr(slash + 1);

    std::string cleanName =
        gtrDisplayIssueName(filename);

    // Quitar extension solo visualmente
    if(cleanName.size() >= 6 &&
       cleanName.compare(
           cleanName.size()-6, 6, ".issue") == 0) {

        cleanName.erase(cleanName.size()-6);
    }

    // Simbolo de la issue
    gtrDrawIssueSymbol(
        gtrIssueTypeFromPath(path),
        x + 7.0f,
        nameY + 7.0f,
        6.0f,
        traceIssueColour(path),
        1.0f,
        true,
        0.0f
    );

    font.setColour(vec4(0.87f, 0.91f, 0.96f, 1.0f));

    font.print(x + 21.0f, nameY,
        "%s", cleanName.c_str());

    // Fecha de creacion
    font.setColour(vec4(0.72f, 0.78f, 0.86f, 1.0f));

    font.print(x, dateY,
        "Fecha de creacion: %s",
        creationDate.c_str());

    // ==========================================
    // LINEA DIVISORIA
    // ==========================================

    glPushAttrib(GL_ENABLE_BIT |
                 GL_CURRENT_BIT |
                 GL_LINE_BIT);

    glDisable(GL_TEXTURE_2D);

    glColor4f(0.35f, 0.40f, 0.48f, 0.55f);
    glLineWidth(1.0f);

    glBegin(GL_LINES);

        glVertex2f(x, dividerY);

        glVertex2f(
            display.width - 20.0f,
            dividerY
        );

    glEnd();

    glPopAttrib();

    // ==========================================
    // PESTANA DE ARCHIVOS VINCULADOS
    // ==========================================

    if(gtrFilesTab) {

        const std::string issuePath =
            gtrNormalizedPath(path);

        std::map<
            std::string,
            std::vector<GTRRelatedFile>
        >::const_iterator it =
            gtrRelatedFiles.find(issuePath);

        const long long now =
            !commitqueue.empty()
                ? (long long)currtime
                : (long long)lasttime;

        std::map<std::string, int> unique;

        if(it != gtrRelatedFiles.end()) {

            for(size_t k = 0;
                k < it->second.size(); ++k) {

                const GTRRelatedFile& f =
                    it->second[k];

                if(f.timestamp <= now)
                    unique[f.path]++;
            }
        }

        const int total = (int)unique.size();
        const int capacity = 5;

        gtrFilesScroll = std::max(
            0,
            std::min(
                gtrFilesScroll,
                std::max(0, total-capacity)
            )
        );

        font.setColour(vec4(
            0.90f, 0.93f, 0.96f, 1.0f
        ));

        font.print(x, countY,
            "Archivos vinculados: %d", total);

        int idx = 0;
        int shown = 0;

        for(std::map<std::string,int>::const_iterator
            f = unique.begin();
            f != unique.end();
            ++f, ++idx) {

            if(idx < gtrFilesScroll) continue;
            if(shown >= capacity) break;

            std::string shortName = f->first;

            if(shortName.size() > 30) {
                shortName = "..." +
                    shortName.substr(
                        shortName.size()-27
                    );
            }

            const float rowY =
                firstY + shown * rowHeight;

            font.setColour(vec4(
                0.78f, 0.84f, 0.94f, 1.0f
            ));

            font.print(x, rowY,
                "%s", shortName.c_str());

            font.setColour(vec4(
                0.753f, 0.518f, 0.988f, 1.0f
            ));

            font.print(
                display.width - 56.0f,
                rowY,
                "x%d", f->second
            );

            ++shown;
        }

        font.setColour(vec4(
            0.72f, 0.78f, 0.86f, 1.0f
        ));

        if(total == 0) {

            font.print(x, firstY + 12.0f,
                "%s", "Sin archivos vinculados");

            font.print(x, firstY + 32.0f,
                "%s", "hasta esta fecha");
        }

        // Paginacion
        font.print(x, footerY,
            "%d-%d de %d | F9: commits",
            total ? gtrFilesScroll + 1 : 0,
            gtrFilesScroll + shown,
            total
        );

        font.print(x, footerY + 18.0f,
            "%s", "Mayus+RePag/AvPag");

        font.setColour(vec4(1.0f));

        return;
    }

    // ==========================================
    // PESTANA DE COMMITS VINCULADOS
    // ==========================================

    std::string p = path;

    while(!p.empty() && p[0] == '/')
        p.erase(0, 1);

    std::map<
        std::string,
        std::vector<TraceLink>
    >::const_iterator it = traceLinks.find(p);

    // Issue sin referencias
    if(it == traceLinks.end() ||
       it->second.empty()) {

        font.setColour(vec4(1.0f));

        font.print(x, countY,
            "%s", "Commits vinculados: 0");

        font.setColour(vec4(
            0.902f, 0.420f, 0.439f, 1.0f
        ));

        font.print(x, firstY + 12.0f,
            "%s", "Sin referencias recuperadas");

        font.setColour(vec4(
            0.72f, 0.78f, 0.86f, 1.0f
        ));

        font.print(x, footerY,
            "%s", "0-0 de 0 | F9: archivos");

        font.setColour(vec4(1.0f));

        return;
    }

    const std::vector<TraceLink>& links =
        it->second;

    const int pageSize = 5;
    const int total = (int)links.size();

    const int maxOffset =
        std::max(0, total-pageSize);

    commitScroll = std::max(
        0,
        std::min(commitScroll, maxOffset)
    );

    const int shown =
        std::min(pageSize, total-commitScroll);

    font.setColour(vec4(1.0f));

    font.print(x, countY,
        "Commits vinculados: %d", total);

    // Listado de commits
    for(int i = 0; i < shown; ++i) {

        const TraceLink& link =
            links[commitScroll+i];

        const float rowY =
            firstY + i * rowHeight;

        vec3 col(0.902f, 0.420f, 0.439f);

        if(link.tier == "explicit") {

            col = vec3(
                0.298f, 0.788f, 0.584f
            );

        } else if(link.tier == "pr") {

            col = vec3(
                0.412f, 0.651f, 0.961f
            );

        } else if(link.tier == "lsa" ||
                  link.tier == "heuristic") {

            col = vec3(
                0.914f, 0.675f, 0.329f
            );
        }

        const std::string tierLabel =
            gtrTierLabel(link.tier);

        font.setColour(vec4(col, 1.0f));

        font.print(x, rowY,
            "%s", tierLabel.c_str());

        font.setColour(vec4(1.0f));

        font.print(x + 90.0f, rowY,
            "%s", link.sha.substr(0,8).c_str());

        font.setColour(vec4(
            0.78f, 0.83f, 0.89f, 1.0f
        ));

        font.print(x + 185.0f, rowY,
            "score: %s", link.score.c_str());
    }

    // Paginacion
    font.setColour(vec4(
        0.74f, 0.79f, 0.85f, 1.0f
    ));

    font.print(x, footerY,
        "%d-%d de %d | F9: archivos",
        commitScroll + 1,
        commitScroll + shown,
        total
    );

    font.print(x, footerY + 18.0f,
        "%s", "Mayus+RePag/AvPag");

    font.setColour(vec4(1.0f));
}



std::string Gource::getIssueCreationDate(
    const std::string& path) const {

    std::string target = path;

    while(!target.empty() && target[0] == '/')
        target.erase(0, 1);

    for(size_t i = 0; i < issueLifetimes.size(); ++i) {

        const IssueLifetime& issue = issueLifetimes[i];

        std::string candidate = issue.path;

        while(!candidate.empty() && candidate[0] == '/')
            candidate.erase(0, 1);

        if(candidate == target && issue.opened > 0) {
            return gtrFormatYMD((time_t)issue.opened);
        }
    }

    return "No disponible";
}


void Gource::drawBackground(float dt) {
    if(!gGourceDrawBackground) return;

    display.setClearColour(vec4(gGourceSettings.background_colour, gGourceSettings.transparent ? 0.0f : 1.0f));
    display.clear();

    if(backgroundtex!=0) {
        glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_BLEND);
        glEnable(GL_TEXTURE_2D);

        glColor4f(1.0, 1.0, 1.0, 1.0);

        glBindTexture(GL_TEXTURE_2D, backgroundtex->textureid);

        glPushMatrix();

            glTranslatef(display.width/2 - backgroundtex->w/2, display.height/2 - backgroundtex->h/2, 0.0f);

            glBegin(GL_QUADS);
                glTexCoord2f(0.0f,0.0f);
                glVertex2i(0, 0);

                glTexCoord2f(1.0f,0.0f);
                glVertex2i(backgroundtex->w, 0);

                glTexCoord2f(1.0f,1.0f);
                glVertex2i(backgroundtex->w, backgroundtex->h);

                glTexCoord2f(0.0f,1.0f);
                glVertex2i(0, backgroundtex->h);
            glEnd();

        glPopMatrix();
    }
}

void Gource::drawScene(float dt) {

    //draw edges

    draw_edges_time = SDL_GetTicks();

    updateAndDrawEdges();

    draw_edges_time = SDL_GetTicks() - draw_edges_time;

    //draw file shadows

    draw_shadows_time = SDL_GetTicks();

    drawFileShadows(dt);

    draw_shadows_time = SDL_GetTicks() - draw_shadows_time;

    //draw actions

    draw_actions_time = SDL_GetTicks();

    drawActions(dt);

    draw_actions_time = SDL_GetTicks() - draw_actions_time;

    //draw files

    draw_files_time = SDL_GetTicks();

    drawFiles(dt);

    draw_files_time = SDL_GetTicks() - draw_files_time;

    //draw users

    draw_users_time = SDL_GetTicks();

    drawUserShadows(dt);

    drawUsers(dt);

    draw_users_time = SDL_GetTicks() - draw_users_time;

    //draw bloom

    draw_bloom_time = SDL_GetTicks();

    drawBloom(dt);

    draw_bloom_time = SDL_GetTicks() - draw_bloom_time;

}

void Gource::updateAndDrawEdges() {

    root->calcEdges();

    if(gGourceSettings.hide_tree) return;

    //switch to 2d
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    const int tracePanelWidth = std::min(390, display.width / 3);
    const int sceneWidth = display.width - tracePanelWidth;

    glOrtho(0, sceneWidth, display.height, 0, -1.0, 1.0);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glEnable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);

    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, beamtex->textureid);

    if(!gGourceSettings.ffp) {

        edge_vbo.reset();

        root->updateEdgeVBO(edge_vbo);

        edge_vbo.update();

        shadow_shader->setSampler2D("tex", 0);
        shadow_shader->setFloat("shadow_strength", 0.5);
        shadow_shader->use();

        vec2 shadow_offset = vec2(2.0, 2.0);

        glPushMatrix();
            glTranslatef(shadow_offset.x, shadow_offset.y, 0.0f);
            edge_vbo.draw();
        glPopMatrix();

        glUseProgramObjectARB(0);

        edge_vbo.draw();

    } else {
        root->drawEdgeShadows();
        root->drawEdges();
    }

    //switch back
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
}

void Gource::drawActions(float dt) {
    if(gGourceSettings.hide_users) return;

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, beamtex->textureid);

    glEnable(GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if(!gGourceSettings.ffp) {

        action_vbo.draw();

    } else {

        //draw actions
        for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
            it->second->drawActions(dt);
        }
    }
}

void Gource::drawBloom(float dt) {
    if(gGourceSettings.hide_bloom) return;

    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc (GL_ONE, GL_ONE);

    if(!gGourceSettings.ffp) {

        bloom_shader->use();

        bloom_vbo.draw();

        glUseProgramObjectARB(0);

    } else {

        //draw 'gourceian blur' around dirnodes
        glBindTexture(GL_TEXTURE_2D, bloomtex->textureid);

        root->drawBloom(dt);
    }
}

void Gource::setMessage(const char* str, ...) {

    char msgbuff[1024];

    va_list vl;

    va_start(vl, str);
        vsnprintf(msgbuff, 1024, str, vl);
    va_end(vl);

    message = std::string(msgbuff);
    message_timer = 5.0;
}

void Gource::screenshot() {

    //get next free recording name
    char pngname[256];
    struct stat finfo;
    int pngno = 1;

    while(pngno < 10000) {
        snprintf(pngname, 256, "gource-%04d.png", pngno);
        if(stat(pngname, &finfo) != 0) break;
        pngno++;
    }

    //write png
    std::string filename(pngname);

    PNGWriter png(gGourceSettings.transparent ? 4 : 3);
    png.screenshot(filename);

    setMessage("Wrote screenshot %s", pngname);
}

void Gource::updateVBOs(float dt) {
    if(gGourceSettings.ffp) return;

    if(!gGourceSettings.hide_users) {

        user_vbo.reset();
        action_vbo.reset();

        //use a separate vbo for each user texture
        for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
            RUser* user = it->second;

            float alpha = user->getAlpha();
            vec3 col   = user->getColour();

            vec2 scaled_dims = user->dims;

            if(gGourceSettings.fixed_user_size) scaled_dims *= (-camera.getPos().z / -starting_z);

            user_vbo.add(user->graphic->textureid, user->getPos() - scaled_dims*0.5f, scaled_dims, vec4(col.x, col.y, col.z, alpha));

            //draw actions
            user->updateActionsVBO(action_vbo);
        }

        user_vbo.update();
        action_vbo.update();
    }

    if(!gGourceSettings.hide_bloom) {
        bloom_vbo.reset();
        root->updateBloomVBO(bloom_vbo, dt);
        bloom_vbo.update();
    }

    if(!gGourceSettings.hide_files) {
        file_vbo.reset();
        root->updateFilesVBO(file_vbo, dt);
        file_vbo.update();
    }
}

void Gource::drawFileShadows(float dt) {
    if(gGourceSettings.hide_files) return;

    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if(!gGourceSettings.ffp) {

        shadow_shader->setSampler2D("tex", 0);
        shadow_shader->setFloat("shadow_strength", 0.5);
        shadow_shader->use();

        glBindTexture(GL_TEXTURE_2D, gGourceSettings.file_graphic->textureid);

        glPushMatrix();
            glTranslatef(2.0f, 2.0f, 0.0f);
            file_vbo.draw();
        glPopMatrix();

        glUseProgramObjectARB(0);
    } else {
        root->drawShadows(dt);
    }
}

void Gource::drawUserShadows(float dt) {
    if(gGourceSettings.hide_users) return;

    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if(!gGourceSettings.ffp) {

        shadow_shader->setSampler2D("tex", 0);
        shadow_shader->setFloat("shadow_strength", 0.5);
        shadow_shader->use();

        vec2 shadow_offset = vec2(2.0, 2.0) * gGourceSettings.user_scale;

        glPushMatrix();
            glTranslatef(shadow_offset.x, shadow_offset.y, 0.0f);

            user_vbo.draw();

        glPopMatrix();

        glUseProgramObjectARB(0);
    } else {
        for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
            it->second->drawShadow(dt);
        }
    }
}

void Gource::drawFiles(float dt) {
    if(gGourceSettings.hide_files) return;


    if(trace_debug) {
        glDisable(GL_TEXTURE_2D);
    } else {
        glEnable(GL_TEXTURE_2D);
    }

    glEnable(GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if(!gGourceSettings.ffp) {
        glBindTexture(GL_TEXTURE_2D, gGourceSettings.file_graphic->textureid);

        file_vbo.draw();
    } else {
        root->drawFiles(dt);
    }
}

void Gource::drawUsers(float dt) {
    if(gGourceSettings.hide_users) return;

    if(trace_debug) {
        glDisable(GL_TEXTURE_2D);
    } else {
        glEnable(GL_TEXTURE_2D);
    }

    glEnable(GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if(!gGourceSettings.ffp) {

        user_vbo.draw();

    } else {

        for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
            it->second->draw(dt);
        }
    }

}

void Gource::draw(float t, float dt) {

    display.mode2D();

    drawBackground(dt);

    if(!commitlog) {
        loadingScreen();
        return;
    }

    Frustum frustum(camera.getPos(), camera.getTarget(), camera.getUp(), camera.getFOV(), camera.getZNear(), camera.getZFar());

    trace_time = SDL_GetTicks();

    if(!gGourceSettings.hide_mouse && cursor.isVisible()) {
        mousetrace(dt);
    } else {
        if(hoverUser) {
            hoverUser->setMouseOver(false);
            hoverUser = 0;
        }
        if(hoverFile) {
            hoverFile->setMouseOver(false);
            hoverFile = 0;
        }
    }

    trace_time = SDL_GetTicks() - trace_time;

    // Ãrea reservada para la visualizaciÃ³n
    const int tracePanelWidth = std::min(390, display.width / 3);
    const int sceneWidth = display.width - tracePanelWidth;

    // La escena 3D se dibuja Ãºnicamente a la izquierda
    glViewport(0, 0, sceneWidth, display.height);


    // Configurar la camara original
    camera.focus();

    // Ajustar la perspectiva al ancho real del arbol
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();

    gluPerspective(
        camera.getFOV(),
        (GLfloat)sceneWidth / (GLfloat)display.height,
        camera.getZNear(),
        camera.getZFar()
    );

// Mantener la matriz de vista configurada por camera.focus()
    glMatrixMode(GL_MODELVIEW);

    //check visibility
    root->checkFrustum(frustum);

    screen_project_time = SDL_GetTicks();

    GLint viewport[4];
    GLdouble modelview[16];
    GLdouble projection[16];

    glGetIntegerv( GL_VIEWPORT, viewport );
    glGetDoublev( GL_MODELVIEW_MATRIX, modelview );
    glGetDoublev( GL_PROJECTION_MATRIX, projection );

    root->calcScreenPos(viewport, modelview, projection);

    for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
        it->second->calcScreenPos(viewport, modelview, projection);
    }

    //need to calc screen pos of selected file if hiding other
    //file names
    if(selectedFile!=0 && gGourceSettings.hide_filenames) {
        selectedFile->calcScreenPos(viewport, modelview, projection);
    }

    screen_project_time = SDL_GetTicks() - screen_project_time;

    //update file and user vbos

    update_vbos_time = SDL_GetTicks();

    updateVBOs(dt);

    update_vbos_time = SDL_GetTicks() - update_vbos_time;

    //draw scene

    draw_scene_time = SDL_GetTicks();

    drawScene(dt);

    drawGrowingIssues();


    gtrDrawRelatedFileHighlights();
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);

    draw_scene_time = SDL_GetTicks() - draw_scene_time;

    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    text_time = text_update_time = SDL_GetTicks();

    // Restaurar viewport completo
    glViewport(0, 0, display.width, display.height);

    // Cambiar a modo 2D
    display.push2D();

    // Dibujar el fondo oscuro del panel
    drawTracePanelBackground();

    // Preparar los textos
    if(!gGourceSettings.ffp) {
        fontmanager.startBuffer();
    }

    // Dibujar la leyenda y los datos de trazabilidad
    drawTraceLegend();

    drawTraceIssuePanel();
    drawActiveIssuesGantt();

    fontdirname.roundCoordinates(false);
    fontdirname.setColour(vec4(gGourceSettings.dir_colour, 1.0f));

    root->drawNames(fontdirname);

   if(!(gGourceSettings.hide_usernames || gGourceSettings.hide_users)) {
        for(std::map<std::string,RUser*>::iterator it = users.begin(); it!=users.end(); it++) {
            RUser* user = it->second;
            if(!user->isSelected()) {
                user->drawName();
            }
        }
    }

    text_update_time = SDL_GetTicks() - text_update_time;

    text_vbo_commit_time = 0;
    text_vbo_draw_time   = 0;

    if(!gGourceSettings.ffp) {

        text_vbo_commit_time = SDL_GetTicks();

        fontmanager.commitBuffer();

        text_vbo_commit_time = SDL_GetTicks() - text_vbo_commit_time;

        text_vbo_draw_time = SDL_GetTicks();

        text_shader->setSampler2D("tex", 0);
        text_shader->setFloat("shadow_strength", 0.7);
        text_shader->setFloat("texel_size", font_texel_size);
        text_shader->use();

        fontmanager.drawBuffer();

        glUseProgramObjectARB(0);

        text_vbo_draw_time = SDL_GetTicks() - text_vbo_draw_time;
    }

    //draw selected item names again so they are over the top
    if(selectedUser !=0) selectedUser->drawName();

    if(selectedFile !=0) {
            selectedFile->drawName();
    }

    //switch back
    display.pop2D();

    text_time = SDL_GetTicks() - text_time;

    if(debug) {
        glDisable(GL_TEXTURE_2D);
        glLineWidth(2.0);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

        track_users ? active_user_bounds.draw() : dir_bounds.draw();
    }

    if(gGourceQuadTreeDebug) {
        glDisable(GL_TEXTURE_2D);

        glLineWidth(1.0);

        glColor4f(0.0f, 1.0f, 0.0f, 1.0f);

        dirNodeTree->outline();

        glColor4f(0.0f, 1.0f, 1.0f, 1.0f);

        userTree->outline();

        glColor4f(0.0f, 1.0f, 0.5f, 1.0f);

        userTree->outlineItems();
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    display.mode2D();

    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);

    vec3 campos = camera.getPos();

    if(logotex!=0) {
        glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_BLEND);
        glEnable(GL_TEXTURE_2D);

        glColor4f(1.0, 1.0, 1.0, 1.0);

        glBindTexture(GL_TEXTURE_2D, logotex->textureid);

        vec2 logopos = vec2(display.width, display.height) - vec2(logotex->w, logotex->h) - gGourceSettings.logo_offset;

        glPushMatrix();

            glTranslatef(logopos.x, logopos.y, 0.0);

            glBegin(GL_QUADS);
                glTexCoord2f(0.0f,0.0f);
                glVertex2i(0, 0);

                glTexCoord2f(1.0f,0.0f);
                glVertex2i(logotex->w, 0);

                glTexCoord2f(1.0f,1.0f);
                glVertex2i(logotex->w, logotex->h);

                glTexCoord2f(0.0f,1.0f);
                glVertex2i(0, logotex->h);
            glEnd();

        glPopMatrix();
    }

    font.roundCoordinates(true);

    if(splash>0.0f) {
        int logowidth = fontlarge.getWidth("Gource");
        int logoheight = 100 * gGourceSettings.font_scale;
        int cwidth    = font.getWidth("Software Version Control Visualization");
        int awidth    = font.getWidth("(C) 2009 Andrew Caudwell");

        vec2 corner(display.width/2 - logowidth/2 - 30.0f * gGourceSettings.font_scale, display.height/2 - 40 * gGourceSettings.font_scale);

        glDisable(GL_TEXTURE_2D);
        glColor4f(0.0f, 0.5f, 1.0f, splash * 0.015f);
        glBegin(GL_QUADS);
            glVertex2f(0.0f,                 corner.y);
            glVertex2f(0.0f,                 corner.y + logoheight);
            glVertex2f(display.width, corner.y + logoheight);
            glVertex2f(display.width, corner.y);
        glEnd();

        glEnable(GL_TEXTURE_2D);

        fontlarge.setColour(vec4(1.0f));
        fontlarge.draw(display.width/2 - logowidth/2,display.height/2 - 30 * gGourceSettings.font_scale, "Gource");

        font.setColour(vec4(1.0f));
        font.draw(display.width/2 - cwidth/2,display.height/2 + 10 * gGourceSettings.font_scale, "Software Version Control Visualization");
        font.draw(display.width/2 - awidth/2,display.height/2 + 30 * gGourceSettings.font_scale, "(C) 2009 Andrew Caudwell");
    }

    // text using the specified font goes here

    fontmedium.setColour(vec4(gGourceSettings.font_colour, 1.0f));

    if(!gGourceSettings.hide_date) {
        fontmedium.draw(display.width/2 - date_x_offset, 20, displaydate);
    }

    if(!gGourceSettings.title.empty()) {
        fontmedium.alignTop(false);
        fontmedium.draw(10, display.height - 10, gGourceSettings.title);
        fontmedium.alignTop(true);
    }

    for(std::list<RCaption*>::iterator it = active_captions.begin(); it!=active_captions.end(); it++) {
        RCaption* caption = *it;

        caption->draw();
    }

    //file key
    file_key.draw();
    file_key.setShow(gGourceSettings.show_key);

    //slider
    if(canSeek()) {
        time_t current_time =
            currtime > 0 ? currtime : lasttime;

        float current_percent =
            timelinePercentForTime(current_time);

        bool requested_differs =
            seekReplay &&
            hasRequestedTime &&
            requestedTime != effectiveTime;

        float requested_percent =
            timelinePercentForTime(requestedTime);

        // Vista previa de la fecha durante el arrastre.
        if(timelineDragging) {

            current_percent = timelineDragPercent;

            current_time = timelineTimeAtPercent(
                timelineDragPercent
            );

            requested_differs = false;
        }
        slider.setCurrent(current_percent, current_time, requested_differs,
                          requested_percent, requestedTime, effectiveTime);
        slider.setReplaying(seekReplay, replayProgress());
        slider.setDateRange(rangeStart, rangeEnd);
        slider.setDateInputMode(dateInputMode);
        slider.setDateInput(dateInputActive, dateInput, dateInputError);

        std::string issue_info1, issue_info2, issue_info3;
        if(issueSearchFound) {
            issue_info1 = "#" + std::to_string(issueSearchNumber) + " " + issueSearchTitle;
            if(issue_info1.size() > 58) issue_info1 = issue_info1.substr(0, 55) + "...";
            issue_info2 = "Creada: " + gtrFormatYMD(issueSearchOpened);
            issue_info3 = "Enter: iniciar | Esc: cancelar";
        } else {
            issue_info3 = "Escriba el ID y pulse Enter";
        }
        slider.setIssueInput(issueInputActive, issueInput, issueInputError,
                             "Buscar issue por ID", issue_info1, issue_info2, issue_info3);
        slider.draw(dt);
    }

    //text box
    if(hoverFile && hoverFile != selectedFile) {

        std::string display_path = hoverFile->path;
        display_path.erase(0,1);

        textbox.setText(hoverFile->getName());
        if(display_path.size()) textbox.addLine(display_path);
        textbox.setColour(hoverFile->getColour());

        textbox.setPos(mousepos, true);
        textbox.draw();
    } else if(hoverUser && hoverUser != selectedUser) {

        textbox.setText(hoverUser->getName());
        textbox.setColour(hoverUser->getColour());

        textbox.setPos(mousepos, true);
        textbox.draw();
    }

    //debug info

    if(debug) {
        font.setColour(vec4(1.0f));

        glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_BLEND);
        glEnable(GL_TEXTURE_2D);

        font.print(1,20, "FPS: %.2f", fps);
        font.print(1,40,"Days Per Second: %.2f",
            gGourceSettings.days_per_second);
        font.print(1,60,"Commit Queue: %d", commitqueue.size());
        font.print(1,80,"Users: %d", users.size());
        font.print(1,100,"Files: %d", files.size());
        font.print(1,120,"Dirs: %d",  gGourceDirMap.size());

        font.print(1,140,"Log Position: %.4f", commitlog->getPercent());
        font.print(1,160,"Camera: (%.2f, %.2f, %.2f)", campos.x, campos.y, campos.z);
        font.print(1,180,"Gravity: %.2f", gGourceForceGravity);
        font.print(1,200,"Update Tree: %u ms", update_dir_tree_time);
        font.print(1,220,"Update VBOs: %u ms", update_vbos_time);
        font.print(1,240,"Projection: %u ms",  screen_project_time);

        font.print(1,260,"Draw Scene: %u ms",  draw_scene_time);
        font.print(1,280," - Edges: %u ms",   draw_edges_time);
        font.print(1,300," - Shadows: %u ms", draw_shadows_time);
        font.print(1,320," - Actions: %u ms", draw_actions_time);
        font.print(1,340," - Files: %u ms",   draw_files_time);
        font.print(1,360," - Users: %u ms",   draw_users_time);
        font.print(1,380," - Bloom: %u ms",   draw_bloom_time);
        font.print(1,400,"Text: %u ms",       text_time);
        font.print(1,420,"- Update: %u ms",   text_update_time);
        font.print(1,440,"- VBO Commit: %u ms", text_vbo_commit_time);
        font.print(1,460,"- VBO Draw: %u ms",   text_vbo_draw_time);
        font.print(1,480,"Mouse Trace: %u ms", trace_time);
        font.print(1,500,"Logic Time: %u ms", logic_time);
        font.print(1,520,"File Inner Loops: %d", gGourceFileInnerLoops);
        font.print(1,540,"User Inner Loops: %d", gGourceUserInnerLoops);

        font.print(1,560,"Dir Inner Loops: %d (QTree items = %d, nodes = %d, max node depth = %d)", gGourceDirNodeInnerLoops,
            dirNodeTree->item_count, dirNodeTree->node_count, dirNodeTree->max_node_depth);

        font.print(1,580,"Dir Bounds Ratio: %.2f, %.5f", dir_bounds.width() / dir_bounds.height(), rotation_remaining_angle);
        font.print(1,600,"String Hash Seed: %d", gStringHashSeed);

        if(!gGourceSettings.ffp) {
            font.print(1,620,"Text VBO: %d/%d vertices, %d texture changes", fontmanager.font_vbo.vertices(), fontmanager.font_vbo.capacity(), fontmanager.font_vbo.texture_changes());
            font.print(1,640,"File VBO: %d/%d vertices, %d texture changes", file_vbo.vertices(), file_vbo.capacity(), file_vbo.texture_changes());
            font.print(1,660,"User VBO: %d/%d vertices, %d texture changes", user_vbo.vertices(), user_vbo.capacity(), user_vbo.texture_changes());
            font.print(1,680,"Action VBO: %d/%d vertices", action_vbo.vertices(), action_vbo.capacity());
            font.print(1,700,"Bloom VBO: %d/%d vertices", bloom_vbo.vertices(), bloom_vbo.capacity());
            font.print(1,720,"Edge VBO: %d/%d vertices",  edge_vbo.vertices(), edge_vbo.capacity());
        }

        if(selectedUser != 0) {

        }

        if(selectedFile != 0) {
            font.print(1,740,"%s: %d files (%d visible)", selectedFile->getDir()->getPath().c_str(),
                    selectedFile->getDir()->fileCount(), selectedFile->getDir()->visibleFileCount());
        }
    }

    mousemoved=false;
    mouseclicked=false;

    if(take_screenshot) {
        screenshot();
        take_screenshot = false;
    }

    if(message_timer > 0.0f) {
        font.setColour(vec4(1.0f));

        glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_BLEND);
        glEnable(GL_TEXTURE_2D);

        font.draw(1, 3, message);
    }
}
