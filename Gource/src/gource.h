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

#ifndef GOURCE_H
#define GOURCE_H

#include <deque>
#include <list>
#include <fstream>
#include <map>
#include <vector>
#include <string>

#include "core/display.h"
#include "core/shader.h"
#include "core/sdlapp.h"
#include "core/fxfont.h"
#include "core/bounds.h"
#include "core/seeklog.h"
#include "core/frustum.h"
#include "core/regex.h"
#include "core/ppm.h"
#include "core/mousecursor.h"

#include "gource_settings.h"

#include "logmill.h"

#include "core/vbo.h"
#include "bloom.h"
#include "slider.h"
#include "textbox.h"
#include "action.h"
#include "caption.h"
#include "file.h"
#include "user.h"
#include "dirnode.h"
#include "zoomcamera.h"
#include "key.h"

class Gource : public SDLApp {
    std::string logfile;

    FrameExporter* frameExporter;

    RLogMill* logmill;

    RCommitLog* commitlog;
    PositionSlider slider;
    ZoomCamera camera;

    FileKey file_key;

    bool debug, trace_debug;
    bool showTraceLegend = true;

    bool manual_zoom;
    bool manual_rotate;
    bool manual_camera;

    float rotation_remaining_angle;

    MouseCursor cursor;

    bool grab_mouse;
    bool mousemoved;
    bool mouseclicked;
    bool mousedragged;

    vec2 cursor_move;

    bool recolour;

    bool use_selection_bounds;
    Bounds2D selection_bounds;

    float rotate_angle;

    vec2 mousepos;

    float last_percent;

    bool stop_position_reached;

    int tag_seq, commit_seq;

    GLint mouse_hits;

    RFile* hoverFile;
    RFile* selectedFile;

    RUser* hoverUser;
    RUser* selectedUser;

    quadbuf  file_vbo;
    quadbuf  user_vbo;
    quadbuf  edge_vbo;
    quadbuf  action_vbo;

    bloombuf bloom_vbo;

    GLuint selectionDepth;

    RDirNode* root;

    std::string displaydate;
    int date_x_offset;

    TextureResource* bloomtex;
    TextureResource* beamtex;
    TextureResource* logotex;
    TextureResource* backgroundtex;
    TextureResource* usertex;

    Shader*          shadow_shader;
    Shader*          text_shader;
    Shader*          bloom_shader;

    float font_texel_size;

    TextBox textbox;

    FXFont font, fontlarge, fontmedium, fontcaption, fontdirname;

    bool first_read;
    bool paused;
    bool reloaded;

    bool take_screenshot;

    float max_tick_rate;
    int frameskip;
    int framecount;

    time_t currtime;
    time_t lasttime;
    float runtime;
    float subseconds;

    float splash;

    float idle_time;

    Uint32 screen_project_time;
    Uint32 draw_edges_time;
    Uint32 draw_shadows_time;
    Uint32 draw_actions_time;
    Uint32 draw_files_time;
    Uint32 draw_users_time;
    Uint32 draw_bloom_time;
    Uint32 update_vbos_time;
    Uint32 update_dir_tree_time;
    Uint32 update_user_tree_time;
    Uint32 draw_scene_time;
    Uint32 logic_time;
    Uint32 trace_time;
    Uint32 text_time;
    Uint32 text_update_time;
    Uint32 text_vbo_commit_time;
    Uint32 text_vbo_draw_time;

    bool track_users;

    Bounds2D dir_bounds;
    Bounds2D user_bounds;
    Bounds2D active_user_bounds;

    int commitqueue_max_size;
    float starting_z;

    std::deque<RCommit> commitqueue;
    std::map<std::string, RUser*> users;
    std::map<std::string, RFile*> files;
    std::map<int, RUser*> tagusermap;

    std::list<RCaption*> captions;
    std::list<RCaption*> active_captions;

    QuadTree* dirNodeTree;
    QuadTree* userTree;

    std::string message;
    float message_timer;
    struct TraceLink {
        std::string sha;
        std::string tier;
        std::string reason;
        std::string score;
    };

    std::map<std::string, std::vector<TraceLink>> traceLinks;

    void loadTraceMetadata(const std::string& filename);

    void setMessage(const char* str, ...);

    void reset();

    RUser* addUser(const std::string& username);
    RFile* addFile(const RCommitFile& cf);

    void deleteUser(RUser* user);
    void deleteFile(RFile* file);

    void selectBackground();
    void selectUser(RUser* user);
    void selectFile(RFile* file);
    void selectNextUser();

    void loadCaptions();

    void readLog();

    void logReadingError(const std::string& error);

    void processCommit(const RCommit& commit, float t);
    void addFileAction(const RCommit& commit, const RCommitFile& cf, RFile* file, float t);

    std::string dateAtPosition(float percent);

    // GTR-TIMELINE-2026-v1: eje temporal real y seek reconstruido.
    std::vector<time_t> timelineEvents;
    time_t timelineStart = 0;
    time_t timelineEnd = 0;
    // Intervalo de reproduccion seleccionado.
    time_t rangeStart = 0;
    time_t rangeEnd = 0;

    bool rangeFinished = false;

    // Tipo de fecha que se esta editando.
    // 0 = fecha exacta (F6).
    // 1 = fecha de inicio.
    // 2 = fecha de fin.
    int dateInputMode = 0;
    bool timelineIndexReady = false;
    // Arrastre de la linea de tiempo.
    bool timelineDragging = false;
    float timelineDragPercent = 0.0f;
    bool seekReplay = false;
    time_t seekReplayTarget = 0;
    time_t requestedTime = 0;
    time_t effectiveTime = 0;
    bool hasRequestedTime = false;
    bool dateInputActive = false;
    std::string dateInput;
    std::string dateInputError;

    // GTR-ISSUE-SEARCH-2026-v1: segunda modalidad, busqueda por ID de issue.
    bool issueInputActive = false;
    std::string issueInput;
    std::string issueInputError;
    bool issueSearchFound = false;
    int issueSearchNumber = 0;
    std::string issueSearchTitle;
    time_t issueSearchOpened = 0;
    void openIssueInput();
    void closeIssueInput();
    void searchIssueInput();
    void applyIssueInput();
    // Seleccion automatica despues de reconstruir.
    bool pendingIssueSelection = false;
    std::string pendingIssuePath;

    void completeIssueSelection();

    void buildTimelineIndex();
    float timelinePercentForTime(time_t t) const;
    time_t timelineTimeAtPercent(float percent) const;
    time_t effectiveEventAtOrBefore(time_t t) const;
    bool timelineHasEventOnDay(time_t t) const;
    float replayProgress() const;
    void seekToTime(time_t target);
    void seekMonth(int delta);
    void applyDateInput();
    void resetDateRange();

    void toggleCameraMode();

    void updateCamera(float dt);

    void updateUsers(float t, float dt);
    void updateDirs(float dt);

    void interactUsers();
    void interactDirs();

    void updateBounds();

    void updateTime(time_t display_time);

    void mousetrace(float dt);

    bool canSeek();
    void seekTo(float percent);

    void zoom(bool zoomin);

    void loadingScreen();
    void drawBackground(float dt);
    void drawTraceLegend();
// =============================================
// GOURCE-TRACE: CICLO DE VIDA DE ISSUES
// =============================================

    struct IssueLifetime {
        std::string path;
        long long opened;
        long long closed;
        std::string kind;
        int number;
    };

    // Almacenar los issues y sus fechas
    std::vector<IssueLifetime> issueLifetimes;
    std::map<int, std::string> issueTitles;

    // Cargar las fechas desde el CSV
    void loadIssueLifetimes();
    void loadIssueTitles();

    // Dibujar el diagrama de Gantt
    void drawActiveIssuesGantt();
    // GTR-UX-PALETA-2026
    vec3 traceIssueColour(const std::string& path) const;
    void drawGrowingIssues();
    // GTR-RELATED-FILES-2026-v1
    struct GTRRelatedFile {
        std::string path, sha, tier;
        long long timestamp;
    };
    std::map<std::string, std::vector<GTRRelatedFile> > gtrRelatedFiles;
    bool gtrFilesTab = true;
    int gtrFilesScroll = 0;
    void gtrLoadRelatedFiles(const std::string& csvPath);
    void gtrDrawRelatedFileHighlights();

    bool handleTracePanelClick();
    int ganttScroll=0;
    bool ganttRecentOnly=true;
    int commitScroll=0;
    void drawTraceIssuePanel();
    std::string getIssueCreationDate(const std::string& path) const;
    void drawTracePanelBackground();

    void drawScene(float dt);

    void updateVBOs(float dt);

    void updateAndDrawEdges();

    void drawFileShadows(float dt);
    void drawUserShadows(float dt);
    void drawActions(float dt);
    void drawFiles(float dt);
    void drawUsers(float dt);
    void drawBloom(float dt);

    void screenshot();

    void changeColours();

    void grabMouse(bool grab_mouse);
public:
    Gource(FrameExporter* frameExporter = 0);
    ~Gource();

    static void writeCustomLog(const std::string& logfile, const std::string& output_file);

    void setCameraMode(const std::string& mode);
    void setCameraMode(bool track_users);
    void setFrameExporter(FrameExporter* exporter, int video_framerate);

    void showSplash();

    bool isBusy();

    void logic(float t, float dt);
    void draw(float t, float dt);

    void init();

    void unload();
    void reload();

    void quit();

    void update(float t, float dt);
    void keyPress(SDL_KeyboardEvent *e);
    void mouseMove(SDL_MouseMotionEvent *e);
    void mouseClick(SDL_MouseButtonEvent *e);
#if SDL_VERSION_ATLEAST(2,0,0)
    void mouseWheel(SDL_MouseWheelEvent *e);
#endif
};

#endif
