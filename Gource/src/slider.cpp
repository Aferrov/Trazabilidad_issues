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

    const int gap = 35;

    float right = (float)display.width
                  - gap - right_margin;

    if(right - gap < 260.0f)
        right = (float)display.width - gap;

    if(right < gap + 80.0f)
        right = gap + 80.0f;

    // En ventanas con escalado DPI el borde inferior puede quedar fuera del
    // area util; mantenemos la barra y sus botones por encima del borde.
    const float bottom_margin = 165.0f;

    bounds.reset();

    bounds.update(
        vec2(
            gap,
            display.height - bottom_margin - 50.0f
        )
    );

    bounds.update(
        vec2(
            right,
            display.height - bottom_margin
        )
    );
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
    return bounds.min.x + 8.0f;
}

float PositionSlider::timelineRight() const {
    return bounds.max.x - 8.0f;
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

PositionSlider::RangeLayout PositionSlider::rangeLayout() const {

    const float gap = 6.0f;
    const float available = timelineWidth();

    RangeLayout layout;

    layout.h = 22.0f;
    layout.y = bounds.min.y - 25.0f;

    // Los tres botones caben si cada uno conserva un ancho minimo util.
    layout.showReset = available >= 3.0f * 60.0f + 2.0f * gap;

    const int count = layout.showReset ? 3 : 2;

    layout.w = std::min(
        155.0f,
        (available - gap * (float)(count - 1)) /
            (float)count
    );

    layout.w = std::max(40.0f, layout.w);

    layout.xs = timelineLeft();
    layout.xe = timelineRight() - layout.w;
    layout.xr =
        (timelineLeft() + timelineRight() - layout.w) * 0.5f;

    return layout;
}

void PositionSlider::setTimeline(time_t start, time_t end) {
    timeline_start = start;
    timeline_end = end;
    buildTicks();
}

void PositionSlider::setDateRange(
    time_t start,
    time_t end
) {
    range_start = start;
    range_end = end;
}


void PositionSlider::setIssueActivity(
    const std::vector<time_t>& dates
) {
    const int bins = 120;

    issue_activity.assign(bins, 0);
    max_issue_activity = 0;

    if(timeline_end <= timeline_start)
        return;

    const double span =
        (double)(timeline_end - timeline_start);

    for(size_t i = 0; i < dates.size(); ++i) {

        time_t date = dates[i];

        if(date < timeline_start ||
           date > timeline_end)
            continue;

        double p =
            (double)(date - timeline_start) / span;

        int index = (int)(p * bins);

        index = std::max(
            0,
            std::min(bins - 1, index)
        );

        issue_activity[index]++;

        max_issue_activity = std::max(
            max_issue_activity,
            issue_activity[index]
        );
    }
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

PositionSlider::Button
PositionSlider::hitButton(vec2 pos) const {

    if(range_start <= 0 || range_end <= 0)
        return BUTTON_NONE;

    const RangeLayout layout = rangeLayout();

    if(pos.y >= layout.y && pos.y <= layout.y + layout.h) {

        if(pos.x >= layout.xs &&
           pos.x <= layout.xs + layout.w)
            return BUTTON_START;

        if(pos.x >= layout.xe &&
           pos.x <= layout.xe + layout.w)
            return BUTTON_END;

        if(layout.showReset &&
           pos.x >= layout.xr &&
           pos.x <= layout.xr + layout.w)
            return BUTTON_RESET;
    }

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

void PositionSlider::drawRangeControls() {

    if(range_start <= 0 || range_end <= 0)
        return;

    char startText[32];
    char endText[32];

    strftime(startText, sizeof(startText),
             "%Y-%m-%d", localtime(&range_start));

    strftime(endText, sizeof(endText),
             "%Y-%m-%d", localtime(&range_end));

    const RangeLayout layout = rangeLayout();

    const float w = layout.w;
    const float h = layout.h;
    const float y = layout.y;
    const float xs = layout.xs;
    const float xe = layout.xe;
    const float xr = layout.xr;
    const bool showReset = layout.showReset;

    // Etiquetas cortas cuando los botones son estrechos.
    const bool compact = w < 150.0f;

    std::string startLabel =
        std::string(compact ? "Ini: " : "Inicio: ") + startText;

    std::string endLabel =
        std::string("Fin: ") + endText;

    glPushAttrib(
        GL_ENABLE_BIT |
        GL_CURRENT_BIT |
        GL_COLOR_BUFFER_BIT |
        GL_LINE_BIT |
        GL_TEXTURE_BIT
    );

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);

    glBlendFunc(GL_SRC_ALPHA,
                GL_ONE_MINUS_SRC_ALPHA);

    float positions[3] = {xs, xe, xr};

    for(int i = 0; i < (showReset ? 3 : 2); ++i) {

        float x = positions[i];

        glColor4f(0.10f, 0.12f, 0.14f, 0.95f);

        glBegin(GL_QUADS);
            glVertex2f(x, y);
            glVertex2f(x+w, y);
            glVertex2f(x+w, y+h);
            glVertex2f(x, y+h);
        glEnd();

        glColor4f(0.32f, 0.38f, 0.42f, 1.0f);

        glBegin(GL_LINE_LOOP);
            glVertex2f(x, y);
            glVertex2f(x+w, y);
            glVertex2f(x+w, y+h);
            glVertex2f(x, y+h);
        glEnd();
    }

    glEnable(GL_TEXTURE_2D);

    font.setColour(
        vec4(0.85f, 0.89f, 0.92f, 1.0f)
    );

    font.draw(xs + 8.0f, y + 4.0f, startLabel);
    font.draw(xe + 8.0f, y + 4.0f, endLabel);
    if(showReset) {

        const std::string resetLabel =
            compact ? "Todo" : "Todo el historial";

        const float textWidth = font.getWidth(resetLabel);

        font.draw(
            xr + (w - textWidth) * 0.5f,
            y + 4.0f,
            resetLabel
        );
    }

    glPopAttrib();
}

void PositionSlider::drawTimeline() {

    const float left = timelineLeft();
    const float right = timelineRight();

    const float y = bounds.max.y - 5.0f;

    const float p = requested_differs
        ? requested_percent
        : current_percent;

    const float current_x = percentToX(p);

    glPushAttrib(
        GL_ENABLE_BIT |
        GL_CURRENT_BIT |
        GL_COLOR_BUFFER_BIT |
        GL_LINE_BIT |
        GL_TEXTURE_BIT
    );

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);

    glBlendFunc(
        GL_SRC_ALPHA,
        GL_ONE_MINUS_SRC_ALPHA
    );

    // Histograma de actividad real de issues.
    if(!issue_activity.empty() &&
    max_issue_activity > 0) {

        const float width = timelineWidth();

        const float bin_width =
            width / (float)issue_activity.size();

        const float max_height = 32.0f;
        const float base_y = y - 8.0f;

        for(size_t i = 0;
            i < issue_activity.size();
            ++i) {

            if(issue_activity[i] == 0)
                continue;

            float ratio =
                (float)issue_activity[i] /
                (float)max_issue_activity;

            float height = std::max(
                2.0f,
                ratio * max_height
            );

            float x1 = left + i * bin_width;

            float x2 = x1 + std::max(
                0.5f,
                bin_width - 2.0f
            );

            float bin_percent =
                ((float)i + 0.5f) /
                (float)issue_activity.size();

            if(bin_percent <= p) {
                // Actividad transcurrida.
                glColor4f(
                    0.33f, 0.73f, 0.60f, 0.90f
                );
            } else {
                // Actividad futura.
                glColor4f(
                    0.32f, 0.35f, 0.38f, 0.90f
                );
            }

            glBegin(GL_QUADS);

                glVertex2f(x1, base_y - height);
                glVertex2f(x2, base_y - height);
                glVertex2f(x2, base_y);
                glVertex2f(x1, base_y);

            glEnd();
        }
    }
    // Barra base gris.
    glColor4f(0.32f, 0.35f, 0.38f, 1.0f);

    glBegin(GL_QUADS);
        glVertex2f(left, y - 2.0f);
        glVertex2f(right, y - 2.0f);
        glVertex2f(right, y + 2.0f);
        glVertex2f(left, y + 2.0f);
    glEnd();

    // Progreso verde.
    glColor4f(0.33f, 0.73f, 0.60f, 1.0f);

    glBegin(GL_QUADS);
        glVertex2f(left, y - 2.0f);
        glVertex2f(current_x, y - 2.0f);
        glVertex2f(current_x, y + 2.0f);
        glVertex2f(left, y + 2.0f);
    glEnd();

    // Indicador circular blanco.
    glColor4f(0.95f, 0.96f, 0.98f, 1.0f);

    const float radius = 5.0f;

    glBegin(GL_TRIANGLE_FAN);

        glVertex2f(current_x, y);

        for(int i = 0; i <= 32; ++i) {

            float angle =
                6.2831853f * (float)i / 32.0f;

            glVertex2f(
                current_x + cosf(angle) * radius,
                y + sinf(angle) * radius
            );
        }

    glEnd();

    glPopAttrib();

    // Etiquetas de los años.
    glEnable(GL_TEXTURE_2D);

    font.setColour(
        vec4(0.65f, 0.69f, 0.74f, 1.0f)
    );

    float last_label_x = -10000.0f;

    for(size_t i = 0; i < ticks.size(); ++i) {

        const TimelineTick& tick = ticks[i];

        if(!tick.major) continue;

        char label[16];

        snprintf(
            label,
            sizeof(label),
            "%d",
            tick.year
        );

        float w = font.getWidth(label);

        float x = percentToX(tick.percent);

        float lx = std::max(
            left,
            std::min(right - w, x - w * 0.5f)
        );

        if(lx - last_label_x < w + 20.0f)
            continue;

        font.draw(lx, y + 9.0f, label);

        last_label_x = lx;
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

void PositionSlider::drawDateInputBox() {
    if(!date_input_active) return;

    const float left = timelineLeft();
    const float right = timelineRight();

    const float width = std::min(330.0f, timelineWidth());
    const float height = 72.0f;

    float x = left;

    // Posicion segun el tipo de fecha.
    if(date_input_mode == 1) {
        // Fecha de inicio: lado izquierdo.
        x = left;

    } else if(date_input_mode == 2) {
        // Fecha de fin: lado derecho.
        x = right - width;

    } else {
        // Fecha exacta (F6): centrado.
        x = left + (right - left - width) * 0.5f;
    }

    // Mantener el cuadro dentro de la linea de tiempo.
    x = std::max(left, std::min(x, right - width));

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
    std::string title = "Fecha exacta (F6)";

    if(date_input_mode == 1)
        title = "Fecha de inicio";

    if(date_input_mode == 2)
        title = "Fecha de fin";

    font.draw(x + 10.0f, y + 3.0f, title);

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

    // Ubicar el buscador dentro del panel derecho.
    const float panelWidth =
        (float)std::min(390, display.width / 3);

    const float width = panelWidth - 40.0f;
    const float height = 75.0f;

    const float x =
        display.width - panelWidth + 20.0f;

    const float y = 15.0f;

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

        font.setColour(
            vec4(0.98f, 0.52f, 0.50f, 1.0f)
        );

        font.draw(
            x + 10.0f,
            y + 49.0f,
            issue_input_error
        );

    } else {

        font.setColour(
            vec4(0.58f, 0.65f, 0.75f, 1.0f)
        );

        font.draw(
            x + 10.0f,
            y + 49.0f,
            "Enter: buscar | Esc: cancelar"
        );
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

void PositionSlider::draw(float dt) {

    (void)dt;

    drawTimeline();
    drawRangeControls();
    drawDateInputBox();
    drawIssueInputBox();

    // Mostrar informacion solo durante
    // la reconstruccion del grafo.
    if(replaying) {

        char buf[64];

        snprintf(
            buf,
            sizeof(buf),
            "Reconstruyendo %d%%",
            (int)(replay_progress * 100.0f)
        );

        glEnable(GL_TEXTURE_2D);

        font.setColour(
            vec4(0.88f, 0.92f, 0.98f, 1.0f)
        );

        float w = font.getWidth(buf);

        float x = bounds.min.x +
            (bounds.width() - w) * 0.5f;

        font.draw(
            x,
            bounds.min.y - 20.0f,
            buf
        );
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}