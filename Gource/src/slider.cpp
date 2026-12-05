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

#include "slider.h"
#include "gource_settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

static std::string sliderFormatDate(time_t t) {
    if(t <= 0) return std::string();

    char buf[32];
    struct tm* info = localtime(&t);
    if(info == 0) return std::string();

    strftime(buf, sizeof(buf), "%Y-%m-%d", info);
    return std::string(buf);
}

static float sliderButtonWidth() {
    return std::max(20.0f, 26.0f * gGourceSettings.font_scale);
}

// PositionSlider

PositionSlider::PositionSlider(float percent) {
    this->percent = percent;
    right_margin = 0.0f;
    timeline_start = 0;
    timeline_end = 0;
    month_count = 0;
    timeline_ready = false;
    current_percent = percent;
    current_time = 0;
    requested_differs = false;
    requested_percent = 0.0f;
    requested_time = 0;
    effective_time = 0;
    effective_percent = 0.0f;
    replaying = false;
    replay_progress = 1.0f;
    date_input_active = false;
    issue_input_active = false;
}

void PositionSlider::init() {
    font = fontmanager.grab(gGourceSettings.font_file, 16 * gGourceSettings.font_scale);
    font.dropShadow(true);

    slidercol = vec3(1.0, 1.0, 1.0);

    mouseover = -1.0;

    mouseover_elapsed = 1.0;
    fade_time = 1.0;
    alpha = 0.0;

    capwidth = 0.0f;

    resize();
}

const Bounds2D& PositionSlider::getBounds() const {
    return bounds;
}

void PositionSlider::resize() {
    int gap = 35;

    float right = (float)display.width - gap - right_margin;
    if(right - gap < 260.0f) right = (float)display.width - gap;
    if(right < gap + 80.0f) right = gap + 80.0f;

    // En ventanas con escalado DPI el borde inferior puede quedar fuera del
    // area util; mantenemos la barra 165 px por encima del borde.
    const float bottom_margin = 165.0f;
    bounds.reset();
    bounds.update(vec2(gap, display.height - bottom_margin - 35.0f));
    bounds.update(vec2(right, display.height - bottom_margin));
}

void PositionSlider::setColour(vec3 col) {
    slidercol = col;
}

void PositionSlider::show() {
    mouseover_elapsed = 0.0;
}

void PositionSlider::setRightMargin(float margin) {
    right_margin = std::max(0.0f, margin);
}

float PositionSlider::timelineLeft() const {
    float bw = sliderButtonWidth();
    float left = bounds.min.x + bw + 5.0f;
    if(left > bounds.max.x - 20.0f) left = bounds.min.x;
    return left;
}

float PositionSlider::timelineRight() const {
    float bw = sliderButtonWidth();
    float right = bounds.max.x - bw * 2.0f - 8.0f;
    if(right < bounds.min.x + 20.0f) right = bounds.max.x;
    return right;
}

float PositionSlider::timelineWidth() const {
    return std::max(1.0f, timelineRight() - timelineLeft());
}

float PositionSlider::percentToX(float p) const {
    p = std::max(0.0f, std::min(1.0f, p));
    return timelineLeft() + timelineWidth() * p;
}

float PositionSlider::xToPercent(float x) const {
    float p = (x - timelineLeft()) / timelineWidth();
    return std::max(0.0f, std::min(1.0f, p));
}

void PositionSlider::setTimeline(time_t start, time_t end) {
    timeline_start = start;
    timeline_end = end;
    buildTicks();
}

void PositionSlider::buildTicks() {
    ticks.clear();
    month_count = 0;
    timeline_ready = timeline_start > 0 && timeline_end > timeline_start;

    if(!timeline_ready) return;

    struct tm start_tm = *localtime(&timeline_start);
    start_tm.tm_mday = 1;
    start_tm.tm_hour = 12;
    start_tm.tm_min = 0;
    start_tm.tm_sec = 0;
    start_tm.tm_isdst = -1;

    time_t t = mktime(&start_tm);
    if(t == (time_t)-1) return;

    const double span = (double)(timeline_end - timeline_start);
    int guard = 0;

    while(t <= timeline_end && guard++ < 2400) {
        struct tm info = *localtime(&t);
        int year = info.tm_year + 1900;
        int month = info.tm_mon + 1;

        float p = (float)((double)(t - timeline_start) / span);
        p = std::max(0.0f, std::min(1.0f, p));

        bool major = (month == 1) || ticks.empty();
        TimelineTick tick;
        tick.percent = p;
        tick.year = year;
        tick.month = month;
        tick.major = major;
        ticks.push_back(tick);

        info.tm_mon += 1;
        info.tm_mday = 1;
        info.tm_hour = 12;
        info.tm_min = 0;
        info.tm_sec = 0;
        info.tm_isdst = -1;

        time_t next = mktime(&info);
        if(next <= t) break;
        t = next;
    }

    month_count = (int)ticks.size();
}

void PositionSlider::setCaption(const std::string& caption) {
    capwidth = 0.0;
    this->caption = caption;

    if(caption.size()) {
        capwidth = font.getWidth(caption.c_str());
    }
}

void PositionSlider::setPercent(float percent) {
    this->percent = percent;
}

void PositionSlider::setCurrent(float percent, time_t time, bool requested_differs,
                                float requested_percent, time_t requested_time,
                                time_t effective_time) {
    current_percent = std::max(0.0f, std::min(1.0f, percent));
    current_time = time;
    this->requested_differs = requested_differs;
    this->requested_percent = std::max(0.0f, std::min(1.0f, requested_percent));
    this->requested_time = requested_time;
    this->effective_time = effective_time;

    if(timeline_ready && effective_time > 0 && timeline_end > timeline_start) {
        effective_percent = (float)((double)(effective_time - timeline_start) /
                                    (double)(timeline_end - timeline_start));
        effective_percent = std::max(0.0f, std::min(1.0f, effective_percent));
    } else {
        effective_percent = 0.0f;
    }
}

void PositionSlider::setReplaying(bool replaying, float progress) {
    this->replaying = replaying;
    this->replay_progress = std::max(0.0f, std::min(1.0f, progress));
}

void PositionSlider::setDateInput(bool active, const std::string& text,
                                  const std::string& error) {
    date_input_active = active;
    date_input_text = text;
    date_input_error = error;
}

void PositionSlider::setIssueInput(bool active, const std::string& text,
                                   const std::string& error, const std::string& title,
                                   const std::string& info1, const std::string& info2,
                                   const std::string& info3) {
    issue_input_active = active;
    issue_input_text = text;
    issue_input_error = error;
    issue_input_title = title;
    issue_input_info1 = info1;
    issue_input_info2 = info2;
    issue_input_info3 = info3;
}

bool PositionSlider::mouseOver(vec2 pos, float* percent_ptr) {
    if(bounds.contains(pos) && hitButton(pos) == BUTTON_NONE) {

        mouseover_elapsed = 0;
        mouseover = pos.x;

        if(percent_ptr != 0) {
            *percent_ptr = xToPercent(pos.x);
        }

        return true;
    }

    mouseover = -1.0;

    return false;
}

bool PositionSlider::click(vec2 pos, float* percent_ptr) {
    if(mouseOver(pos, &percent)) {

        if(percent_ptr != 0) {
            *percent_ptr = percent;
        }

        return true;
    }

    return false;
}

PositionSlider::Button PositionSlider::hitButton(vec2 pos) const {
    if(!bounds.contains(pos)) return BUTTON_NONE;

    float bw = sliderButtonWidth();

    if(pos.x <= bounds.min.x + bw + 2.0f) return BUTTON_PREV;
    if(pos.x >= bounds.max.x - bw - 2.0f) return BUTTON_NEXT;
    if(pos.x >= bounds.max.x - bw * 2.0f - 4.0f &&
       pos.x <  bounds.max.x - bw - 2.0f) return BUTTON_ISSUE;

    return BUTTON_NONE;
}

void PositionSlider::logic(float dt) {

    if(mouseover < 0.0 && mouseover_elapsed < fade_time) mouseover_elapsed += dt;

    if(mouseover_elapsed < fade_time && alpha < 1.0) {
        alpha = std::min(1.0f, alpha+dt);

    } else if(mouseover_elapsed >= fade_time && alpha > 0.0) {

        alpha = std::max(0.0f, alpha-dt);

    }
}

void PositionSlider::drawTimeline() {
    const float left = timelineLeft();
    const float right = timelineRight();
    const float width = timelineWidth();
    const float mid_y = (bounds.min.y + bounds.max.y) * 0.5f;

    const float button_w = sliderButtonWidth();
    const float label_top = bounds.min.y + 1.0f;
    const float tick_top = bounds.min.y + 19.0f;
    const float tick_bottom = bounds.max.y - 3.0f;

    const vec4 bg(0.045f, 0.055f, 0.075f, 0.94f);
    const vec4 border(0.40f, 0.51f, 0.66f, 0.95f);
    const vec4 dim(0.30f, 0.38f, 0.50f, 0.75f);
    const vec4 bright(0.78f, 0.85f, 0.95f, 0.95f);
    const vec4 requested_col(0.96f, 0.76f, 0.35f, 1.0f);
    const vec4 effective_col(0.35f, 0.85f, 0.95f, 1.0f);

    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT | GL_TEXTURE_BIT);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);

    // Sombra de la barra.
    glColor4f(0.0f, 0.0f, 0.0f, 0.45f);
    glBegin(GL_QUADS);
        glVertex2f(bounds.min.x + 2.0f, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x + 2.0f, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x + 2.0f, bounds.max.y + 2.0f);
        glVertex2f(bounds.min.x + 2.0f, bounds.max.y + 2.0f);
    glEnd();

    // Fondo.
    glColor4f(bg.x, bg.y, bg.z, bg.w);
    glBegin(GL_QUADS);
        glVertex2f(bounds.min.x, bounds.min.y);
        glVertex2f(bounds.max.x, bounds.min.y);
        glVertex2f(bounds.max.x, bounds.max.y);
        glVertex2f(bounds.min.x, bounds.max.y);
    glEnd();

    // Progreso (reconstruccion o posicion actual).
    float progress_x = replaying ? left + width * replay_progress : percentToX(current_percent);
    glColor4f(0.22f, 0.48f, 0.78f, 0.18f);
    glBegin(GL_QUADS);
        glVertex2f(left, bounds.min.y + 1.0f);
        glVertex2f(progress_x, bounds.min.y + 1.0f);
        glVertex2f(progress_x, bounds.max.y - 1.0f);
        glVertex2f(left, bounds.max.y - 1.0f);
    glEnd();

    // Linea central.
    glColor4f(dim.x, dim.y, dim.z, 0.75f);
    glLineWidth(1.0f);
    glBegin(GL_LINES);
        glVertex2f(left, mid_y);
        glVertex2f(right, mid_y);
    glEnd();

    // Marcas de anio/mes.
    const float month_spacing = month_count > 0 ? width / (float)month_count : 0.0f;
    const bool draw_months = month_count > 0 && month_spacing >= 4.0f;

    for(size_t i=0; i<ticks.size(); ++i) {
        const TimelineTick& tick = ticks[i];
        if(!tick.major && !draw_months) continue;

        float x = percentToX(tick.percent);
        if(tick.major) {
            glColor4f(bright.x, bright.y, bright.z, bright.w);
            glLineWidth(1.5f);
            glBegin(GL_LINES);
                glVertex2f(x, tick_top);
                glVertex2f(x, tick_bottom);
            glEnd();
        } else {
            glColor4f(dim.x, dim.y, dim.z, 0.60f);
            glLineWidth(1.0f);
            glBegin(GL_LINES);
                glVertex2f(x, bounds.min.y + 24.0f);
                glVertex2f(x, tick_bottom);
            glEnd();
        }
    }

    // Borde.
    glColor4f(border.x, border.y, border.z, border.w);
    glLineWidth(1.2f);
    glBegin(GL_LINE_LOOP);
        glVertex2f(bounds.min.x, bounds.min.y);
        glVertex2f(bounds.max.x, bounds.min.y);
        glVertex2f(bounds.max.x, bounds.max.y);
        glVertex2f(bounds.min.x, bounds.max.y);
    glEnd();

    // Marcador de la fecha efectiva (ultimo evento <= solicitada).
    if(requested_differs && effective_time > 0) {
        float x = percentToX(effective_percent);
        glColor4f(effective_col.x, effective_col.y, effective_col.z, 0.95f);
        glLineWidth(2.0f);
        for(float y = bounds.min.y + 3.0f; y < bounds.max.y - 2.0f; y += 7.0f) {
            float y2 = std::min(y + 4.0f, bounds.max.y - 2.0f);
            glBegin(GL_LINES);
                glVertex2f(x, y);
                glVertex2f(x, y2);
            glEnd();
        }
        glBegin(GL_QUADS);
            glVertex2f(x - 3.0f, bounds.max.y - 5.0f);
            glVertex2f(x + 3.0f, bounds.max.y - 5.0f);
            glVertex2f(x + 3.0f, bounds.max.y - 1.0f);
            glVertex2f(x - 3.0f, bounds.max.y - 1.0f);
        glEnd();
    }

    // Marcador de la fecha solicitada.
    if(requested_differs && requested_time > 0) {
        float x = percentToX(requested_percent);
        glColor4f(requested_col.x, requested_col.y, requested_col.z, 0.95f);
        glLineWidth(1.8f);
        for(float y = bounds.min.y + 3.0f; y < bounds.max.y - 2.0f; y += 7.0f) {
            float y2 = std::min(y + 4.0f, bounds.max.y - 2.0f);
            glBegin(GL_LINES);
                glVertex2f(x, y);
                glVertex2f(x, y2);
            glEnd();
        }
        glBegin(GL_TRIANGLES);
            glVertex2f(x - 4.0f, bounds.min.y + 1.0f);
            glVertex2f(x + 4.0f, bounds.min.y + 1.0f);
            glVertex2f(x, bounds.min.y + 8.0f);
        glEnd();
    }

    // Marcador de posicion actual.
    float current_x = percentToX(current_percent);
    glColor4f(slidercol.x, slidercol.y, slidercol.z, 1.0f);
    glLineWidth(2.2f);
    glBegin(GL_LINES);
        glVertex2f(current_x, bounds.min.y + 1.0f);
        glVertex2f(current_x, bounds.max.y - 1.0f);
    glEnd();

    glBegin(GL_QUADS);
        glVertex2f(current_x - 5.0f, bounds.min.y + 1.0f);
        glVertex2f(current_x + 5.0f, bounds.min.y + 1.0f);
        glVertex2f(current_x + 5.0f, bounds.min.y + 6.0f);
        glVertex2f(current_x - 5.0f, bounds.min.y + 6.0f);
    glEnd();

    // Botones de mes anterior / siguiente.
    glColor4f(0.07f, 0.09f, 0.13f, 0.98f);
    glBegin(GL_QUADS);
        glVertex2f(bounds.min.x + 2.0f, bounds.min.y + 2.0f);
        glVertex2f(bounds.min.x + 2.0f + button_w, bounds.min.y + 2.0f);
        glVertex2f(bounds.min.x + 2.0f + button_w, bounds.max.y - 2.0f);
        glVertex2f(bounds.min.x + 2.0f, bounds.max.y - 2.0f);
        glVertex2f(bounds.max.x - 2.0f - button_w, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x - 2.0f, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x - 2.0f, bounds.max.y - 2.0f);
        glVertex2f(bounds.max.x - 2.0f - button_w, bounds.max.y - 2.0f);
        // GTR-ISSUE-SEARCH-2026-v1: boton de lupita para buscar por ID.
        glVertex2f(bounds.max.x - 4.0f - button_w * 2.0f, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x - 4.0f - button_w, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x - 4.0f - button_w, bounds.max.y - 2.0f);
        glVertex2f(bounds.max.x - 4.0f - button_w * 2.0f, bounds.max.y - 2.0f);
    glEnd();

    glColor4f(border.x, border.y, border.z, 0.90f);
    glLineWidth(1.0f);
    glBegin(GL_LINE_LOOP);
        glVertex2f(bounds.min.x + 2.0f, bounds.min.y + 2.0f);
        glVertex2f(bounds.min.x + 2.0f + button_w, bounds.min.y + 2.0f);
        glVertex2f(bounds.min.x + 2.0f + button_w, bounds.max.y - 2.0f);
        glVertex2f(bounds.min.x + 2.0f, bounds.max.y - 2.0f);
    glEnd();
    glBegin(GL_LINE_LOOP);
        glVertex2f(bounds.max.x - 2.0f - button_w, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x - 2.0f, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x - 2.0f, bounds.max.y - 2.0f);
        glVertex2f(bounds.max.x - 2.0f - button_w, bounds.max.y - 2.0f);
    glEnd();
    glBegin(GL_LINE_LOOP);
        glVertex2f(bounds.max.x - 4.0f - button_w * 2.0f, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x - 4.0f - button_w, bounds.min.y + 2.0f);
        glVertex2f(bounds.max.x - 4.0f - button_w, bounds.max.y - 2.0f);
        glVertex2f(bounds.max.x - 4.0f - button_w * 2.0f, bounds.max.y - 2.0f);
    glEnd();

    // Icono de lupita.
    {
        const float cx = bounds.max.x - 4.0f - button_w * 1.5f;
        const float cy = (bounds.min.y + bounds.max.y) * 0.5f - 2.0f;
        const float r  = std::max(3.0f, button_w * 0.18f);
        glColor4f(0.82f, 0.88f, 0.96f, 1.0f);
        glLineWidth(1.6f);
        glBegin(GL_LINE_LOOP);
        for(int i=0; i<18; ++i) {
            const float a = 6.2831853f * (float)i / 18.0f;
            glVertex2f(cx + r * std::cos(a), cy + r * std::sin(a));
        }
        glEnd();
        glBegin(GL_LINES);
            glVertex2f(cx + r * 0.72f, cy + r * 0.72f);
            glVertex2f(cx + r * 1.75f, cy + r * 1.75f);
        glEnd();
    }

    glPopAttrib();

    // Etiquetas de anio.
    glEnable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    font.setColour(vec4(0.78f, 0.85f, 0.95f, 1.0f));

    float last_label_x = -10000.0f;
    for(size_t i=0; i<ticks.size(); ++i) {
        const TimelineTick& tick = ticks[i];
        if(!tick.major) continue;

        char label[16];
        snprintf(label, sizeof(label), "%d", tick.year);
        float lw = font.getWidth(label);
        float x = percentToX(tick.percent);
        float lx = std::max(left + 1.0f, std::min(right - lw - 1.0f, x - lw * 0.5f));

        if(lx - last_label_x < lw + 8.0f) continue;

        font.draw(lx, label_top, label);
        last_label_x = lx;
    }

    // Texto de los botones.
    font.setColour(vec4(0.82f, 0.88f, 0.96f, 1.0f));
    std::string prev = "<<";
    std::string next = ">>";
    float prev_w = font.getWidth(prev);
    float next_w = font.getWidth(next);
    font.draw(bounds.min.x + 2.0f + (button_w - prev_w) * 0.5f,
              bounds.min.y + 8.0f, prev);
    font.draw(bounds.max.x - 2.0f - button_w + (button_w - next_w) * 0.5f,
              bounds.min.y + 8.0f, next);

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

void PositionSlider::drawDateInputBox() {
    if(!date_input_active) return;

    const float left = timelineLeft();
    const float width = std::min(330.0f, timelineWidth());
    const float height = 72.0f;

    float x = left;
    if(x + width > bounds.max.x - 2.0f) x = std::max(bounds.min.x + 2.0f, bounds.max.x - width - 2.0f);

    float y = bounds.min.y - height - 38.0f;
    if(y < 10.0f) y = 10.0f;

    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT | GL_TEXTURE_BIT);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);

    glColor4f(0.0f, 0.0f, 0.0f, 0.55f);
    glBegin(GL_QUADS);
        glVertex2f(x + 2.0f, y + 2.0f);
        glVertex2f(x + width + 2.0f, y + 2.0f);
        glVertex2f(x + width + 2.0f, y + height + 2.0f);
        glVertex2f(x + 2.0f, y + height + 2.0f);
    glEnd();

    glColor4f(0.045f, 0.055f, 0.075f, 0.98f);
    glBegin(GL_QUADS);
        glVertex2f(x, y);
        glVertex2f(x + width, y);
        glVertex2f(x + width, y + height);
        glVertex2f(x, y + height);
    glEnd();

    glColor4f(0.40f, 0.51f, 0.66f, 0.95f);
    glLineWidth(1.2f);
    glBegin(GL_LINE_LOOP);
        glVertex2f(x, y);
        glVertex2f(x + width, y);
        glVertex2f(x + width, y + height);
        glVertex2f(x, y + height);
    glEnd();

    glColor4f(0.020f, 0.028f, 0.045f, 1.0f);
    glBegin(GL_QUADS);
        glVertex2f(x + 8.0f, y + 23.0f);
        glVertex2f(x + width - 8.0f, y + 23.0f);
        glVertex2f(x + width - 8.0f, y + 43.0f);
        glVertex2f(x + 8.0f, y + 43.0f);
    glEnd();

    glColor4f(0.40f, 0.51f, 0.66f, 0.75f);
    glBegin(GL_LINE_LOOP);
        glVertex2f(x + 8.0f, y + 23.0f);
        glVertex2f(x + width - 8.0f, y + 23.0f);
        glVertex2f(x + width - 8.0f, y + 43.0f);
        glVertex2f(x + 8.0f, y + 43.0f);
    glEnd();

    glPopAttrib();

    glEnable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    font.setColour(vec4(0.78f, 0.85f, 0.95f, 1.0f));
    font.draw(x + 10.0f, y + 3.0f, "Fecha exacta (F6)");

    std::string input = date_input_text;
    if(input.empty()) {
        font.setColour(vec4(0.42f, 0.50f, 0.62f, 1.0f));
        input = "YYYY-MM-DD";
    } else {
        font.setColour(vec4(1.0f, 1.0f, 1.0f, 1.0f));
    }
    font.draw(x + 12.0f, y + 27.0f, input + "_");

    if(!date_input_error.empty()) {
        font.setColour(vec4(0.98f, 0.52f, 0.50f, 1.0f));
        font.draw(x + 10.0f, y + 49.0f, date_input_error);
    } else {
        font.setColour(vec4(0.58f, 0.65f, 0.75f, 1.0f));
        font.draw(x + 10.0f, y + 49.0f, "Enter: ir   Esc: cancelar");
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

void PositionSlider::drawIssueInputBox() {
    if(!issue_input_active) return;

    const float left = timelineLeft();
    const float width = std::min(390.0f, timelineWidth());
    const float height = 118.0f;

    float x = left;
    if(x + width > bounds.max.x - 2.0f) x = std::max(bounds.min.x + 2.0f, bounds.max.x - width - 2.0f);

    float y = bounds.min.y - height - 38.0f;
    if(y < 10.0f) y = 10.0f;

    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT | GL_LINE_BIT | GL_TEXTURE_BIT);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);

    glColor4f(0.0f, 0.0f, 0.0f, 0.55f);
    glBegin(GL_QUADS);
        glVertex2f(x + 2.0f, y + 2.0f);
        glVertex2f(x + width + 2.0f, y + 2.0f);
        glVertex2f(x + width + 2.0f, y + height + 2.0f);
        glVertex2f(x + 2.0f, y + height + 2.0f);
    glEnd();

    glColor4f(0.045f, 0.055f, 0.075f, 0.98f);
    glBegin(GL_QUADS);
        glVertex2f(x, y);
        glVertex2f(x + width, y);
        glVertex2f(x + width, y + height);
        glVertex2f(x, y + height);
    glEnd();

    glColor4f(0.40f, 0.51f, 0.66f, 0.95f);
    glLineWidth(1.2f);
    glBegin(GL_LINE_LOOP);
        glVertex2f(x, y);
        glVertex2f(x + width, y);
        glVertex2f(x + width, y + height);
        glVertex2f(x, y + height);
    glEnd();

    glColor4f(0.020f, 0.028f, 0.045f, 1.0f);
    glBegin(GL_QUADS);
        glVertex2f(x + 8.0f, y + 23.0f);
        glVertex2f(x + width - 8.0f, y + 23.0f);
        glVertex2f(x + width - 8.0f, y + 43.0f);
        glVertex2f(x + 8.0f, y + 43.0f);
    glEnd();

    glColor4f(0.40f, 0.51f, 0.66f, 0.75f);
    glBegin(GL_LINE_LOOP);
        glVertex2f(x + 8.0f, y + 23.0f);
        glVertex2f(x + width - 8.0f, y + 23.0f);
        glVertex2f(x + width - 8.0f, y + 43.0f);
        glVertex2f(x + 8.0f, y + 43.0f);
    glEnd();

    glPopAttrib();

    glEnable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    font.setColour(vec4(0.78f, 0.85f, 0.95f, 1.0f));
    font.draw(x + 10.0f, y + 3.0f, issue_input_title);

    std::string input = issue_input_text;
    if(input.empty()) {
        font.setColour(vec4(0.42f, 0.50f, 0.62f, 1.0f));
        input = "Numero de issue";
    } else {
        font.setColour(vec4(1.0f, 1.0f, 1.0f, 1.0f));
    }
    font.draw(x + 12.0f, y + 27.0f, input + "_");

    if(!issue_input_error.empty()) {
        font.setColour(vec4(0.98f, 0.52f, 0.50f, 1.0f));
        font.draw(x + 10.0f, y + 49.0f, issue_input_error);
        font.setColour(vec4(0.58f, 0.65f, 0.75f, 1.0f));
        font.draw(x + 10.0f, y + 69.0f, issue_input_info3);
    } else {
        font.setColour(vec4(0.86f, 0.92f, 0.99f, 1.0f));
        font.draw(x + 10.0f, y + 49.0f, issue_input_info1);
        font.setColour(vec4(0.96f, 0.76f, 0.35f, 1.0f));
        font.draw(x + 10.0f, y + 69.0f, issue_input_info2);
        font.setColour(vec4(0.58f, 0.65f, 0.75f, 1.0f));
        font.draw(x + 10.0f, y + 89.0f, issue_input_info3);
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

void PositionSlider::draw(float dt) {
    (void)dt;

    drawTimeline();
    drawDateInputBox();
    drawIssueInputBox();

    glEnable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    // Etiqueta superior: hover, estado solicitado/efectivo o fecha actual.
    if(caption.size() && mouseover >= 0.0) {
        int height_offset = 25 * gGourceSettings.font_scale;
        float x = std::min((double)bounds.max.x - capwidth - 1.0,
                           std::max((double)bounds.min.x + 1.0,
                                    mouseover - (capwidth/2.0)));
        font.setColour(vec4(1.0f, 1.0f, 1.0f, 1.0f));
        font.draw(x, bounds.min.y - height_offset, caption);

    } else if(requested_differs) {
        std::string sol = "Sol " + sliderFormatDate(requested_time);
        std::string efe = "Efe " + sliderFormatDate(effective_time);
        float sol_w = font.getWidth(sol);
        float efe_w = font.getWidth(efe);
        float gap = 14.0f;
        float total = sol_w + gap + efe_w;
        float x = bounds.min.x + std::max(2.0f, (bounds.width() - total) * 0.5f);
        if(x + total > bounds.max.x - 2.0f) x = std::max(bounds.min.x + 2.0f, bounds.max.x - total - 2.0f);

        font.setColour(vec4(0.96f, 0.76f, 0.35f, 1.0f));
        font.draw(x, bounds.min.y - 25.0f, sol);
        font.setColour(vec4(0.35f, 0.85f, 0.95f, 1.0f));
        font.draw(x + sol_w + gap, bounds.min.y - 25.0f, efe);

    } else {
        std::string info;
        if(replaying) {
            char buf[64];
            snprintf(buf, sizeof(buf), "Reconstruyendo %d%%  ", (int)(replay_progress * 100.0f));
            info = std::string(buf);
        }
        info += sliderFormatDate(current_time);
        font.setColour(replaying ? vec4(0.96f, 0.76f, 0.35f, 1.0f)
                                 : vec4(0.88f, 0.92f, 0.98f, 1.0f));
        float w = font.getWidth(info);
        float x = bounds.min.x + std::max(2.0f, (bounds.width() - w) * 0.5f);
        if(x + w > bounds.max.x - 2.0f) x = std::max(bounds.min.x + 2.0f, bounds.max.x - w - 2.0f);
        font.draw(x, bounds.min.y - 25.0f, info);
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}
