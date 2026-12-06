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

#ifndef POS_SLIDER_H
#define POS_SLIDER_H

#include <string>
#include <vector>
#include <ctime>

#include "core/logger.h"
#include "core/bounds.h"
#include "core/fxfont.h"

class PositionSlider {

public:
    enum Button {
        BUTTON_NONE = 0,
        BUTTON_PREV,
        BUTTON_NEXT,
        BUTTON_ISSUE,
        BUTTON_START,
        BUTTON_END,
        BUTTON_RESET
    };

    struct TimelineTick {
        float percent;
        int year;
        int month;
        bool major;
    };

private:
    FXFont font;

    Bounds2D bounds;
    float percent;
    float mouseover;
    float mouseover_elapsed;
    float fade_time;
    float alpha;

    vec3 slidercol;

    float capwidth;
    std::string caption;

    float right_margin;
    time_t timeline_start;
    time_t timeline_end;
    std::vector<TimelineTick> ticks;
    int month_count;
    bool timeline_ready;
    time_t range_start = 0;
    time_t range_end = 0;
    // Histograma de actividad de issues.
    std::vector<int> issue_activity;
    int max_issue_activity = 0;

    float current_percent;
    time_t current_time;
    bool requested_differs;
    float requested_percent;
    time_t requested_time;
    time_t effective_time;
    float effective_percent;

    bool replaying;
    float replay_progress;

    bool date_input_active;
    int date_input_mode = 0;
    std::string date_input_text;
    std::string date_input_error;

    bool issue_input_active;
    std::string issue_input_text;
    std::string issue_input_error;
    std::string issue_input_title;
    std::string issue_input_info1;
    std::string issue_input_info2;
    std::string issue_input_info3;

    struct RangeLayout {
        float w;
        float h;
        float y;
        float xs;
        float xe;
        float xr;
        bool showReset;
    };

    float timelineLeft() const;
    float timelineRight() const;
    float timelineWidth() const;
    float percentToX(float p) const;
    float xToPercent(float x) const;
    RangeLayout rangeLayout() const;

    void buildTicks();
    void drawTimeline();
    void drawRangeControls();
    void drawDateInputBox();
    void drawIssueInputBox();

public:
    PositionSlider(float percent = 0.0f);

    void init();

    void setDateInputMode(int mode) {
        date_input_mode = mode;
    }

    void setColour(vec3 col);

    void setCaption(const std::string& cap);

    void setPercent(float percent);

    void setTimeline(time_t start, time_t end);

    void setDateRange(time_t start, time_t end);

    void setIssueActivity(const std::vector<time_t>& dates
    );

    void setCurrent(float percent, time_t time, bool requested_differs,
                    float requested_percent, time_t requested_time,
                    time_t effective_time);

    void setReplaying(bool replaying, float progress);

    void setDateInput(bool active, const std::string& text,
                      const std::string& error);

    void setIssueInput(bool active, const std::string& text,
                       const std::string& error, const std::string& title,
                       const std::string& info1, const std::string& info2,
                       const std::string& info3);

    void setRightMargin(float margin);

    void resize();

    void show();

    const Bounds2D& getBounds() const;

    bool mouseOver(vec2 pos, float* percent_ptr);
    bool click(vec2 pos, float* percent_ptr);
    Button hitButton(vec2 pos) const;

    void logic(float dt);
    void draw(float dt);
};

#endif
