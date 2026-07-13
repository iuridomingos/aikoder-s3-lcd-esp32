#include "robot_face_display.h"
#include "audio_codec.h"
#include "application.h"
#include "device_state.h"

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <cstring>
#include <cmath>

#define TAG "RobotFaceDisplay"

// Layout (tela 240x296 portrait; coordenadas ABSOLUTAS, adaptadas do mockup
// original 296x240 landscape via deslocamento de centro: x-28, y+28).
// Centro da tela: (120, 148).
static constexpr int kCx = 120, kCy = 148;
static constexpr int kEyeW = 68, kEyeH = 80;
static constexpr int kEyeWAttentive = 76, kEyeHAttentive = 90;
static constexpr int kEyeCxL = 70, kEyeCxR = 170, kEyeCy = 136;
static constexpr int kPupilR = 12;
static constexpr int kPupilCy = 144;
static constexpr int kLidW = 56, kLidH = 10;
static constexpr int kZzzOffsetX = 65, kZzzOffsetY = -78;
static constexpr int kGazeMaxDx = 12, kGazeMaxDy = 8;
static constexpr int kBrowW = 8;   // espessura das linhas de sobrancelha/boca
static constexpr int kMouthLineW = 8;

RobotFaceDisplay::RobotFaceDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                                    int width, int height, int offset_x, int offset_y,
                                    bool mirror_x, bool mirror_y, bool swap_xy)
    : SpiLcdDisplay(panel_io, panel, width, height, offset_x, offset_y, mirror_x, mirror_y, swap_xy) {
}

RobotFaceDisplay::~RobotFaceDisplay() {
    if (blink_timer_) lv_timer_del(blink_timer_);
    if (blink_end_timer_) lv_timer_del(blink_end_timer_);
    if (gaze_timer_) lv_timer_del(gaze_timer_);
    if (gaze_end_timer_) lv_timer_del(gaze_end_timer_);
}

void RobotFaceDisplay::SetAudioCodecForSync(AudioCodec* codec) {
    audio_codec_ = codec;
    if (audio_codec_ != nullptr) {
        audio_codec_->SetAudioLevelCallback([this](float level) {
            // Executa na task de saída de áudio - precisa do lock do LVGL.
            OnAudioLevel(level);
        });
    }
}

void RobotFaceDisplay::SetupUI() {
    // Só a UI normal (status/texto) é construída no boot. Os widgets do rosto
    // são criados sob demanda na primeira vez que o modo rosto é ativado, para
    // não competir por RAM com o pico de TLS do OTA/MQTT durante a inicialização.
    SpiLcdDisplay::SetupUI();
}

void RobotFaceDisplay::CreateFaceWidgets() {
    DisplayLockGuard lock(this);
    auto screen = lv_screen_active();

    face_container_ = lv_obj_create(screen);
    lv_obj_set_size(face_container_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_radius(face_container_, 0, 0);
    lv_obj_set_style_pad_all(face_container_, 0, 0);
    lv_obj_set_style_border_width(face_container_, 0, 0);
    lv_obj_set_style_bg_color(face_container_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(face_container_, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(face_container_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_align(face_container_, LV_ALIGN_CENTER, 0, 0);

    // --- Olhos: contorno (anel), não preenchidos.
    auto make_eye = [&](int x_off) {
        lv_obj_t* eye = lv_obj_create(face_container_);
        lv_obj_set_size(eye, kEyeW, kEyeH);
        lv_obj_set_style_radius(eye, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(eye, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(eye, 7, 0);
        lv_obj_set_style_border_color(eye, lv_color_white(), 0);
        lv_obj_set_scrollbar_mode(eye, LV_SCROLLBAR_MODE_OFF);
        lv_obj_align(eye, LV_ALIGN_CENTER, x_off, kEyeCy - kCy);
        return eye;
    };
    left_eye_ = make_eye(kEyeCxL - kCx);
    right_eye_ = make_eye(kEyeCxR - kCx);

    auto make_pupil = [&](int x_off) {
        lv_obj_t* pupil = lv_obj_create(face_container_);
        lv_obj_set_size(pupil, kPupilR * 2, kPupilR * 2);
        lv_obj_set_style_radius(pupil, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(pupil, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(pupil, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(pupil, 0, 0);
        lv_obj_set_scrollbar_mode(pupil, LV_SCROLLBAR_MODE_OFF);
        lv_obj_align(pupil, LV_ALIGN_CENTER, x_off, kPupilCy - kCy);
        lv_obj_add_flag(pupil, LV_OBJ_FLAG_HIDDEN);
        return pupil;
    };
    left_pupil_ = make_pupil(kEyeCxL - kCx);
    right_pupil_ = make_pupil(kEyeCxR - kCx);

    // --- Olho fechado: uma linha curva de verdade (não o anel encolhido),
    // para não parecer uma "bolinha" - é o mesmo desenho usado para dormir,
    // piscar e para as expressões com olhos semicerrados/fechados.
    auto make_closed_eye = [&](lv_point_precise_t* pts) {
        lv_obj_t* line = lv_line_create(face_container_);
        lv_obj_set_size(line, LV_HOR_RES, LV_VER_RES);
        lv_obj_set_pos(line, 0, 0);
        lv_obj_set_style_line_width(line, 7, 0);
        lv_obj_set_style_line_rounded(line, true, 0);
        lv_obj_set_style_line_color(line, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(line, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(line, 0, 0);
        lv_line_set_points(line, pts, 3);
        lv_obj_add_flag(line, LV_OBJ_FLAG_HIDDEN);
        return line;
    };
    eye_closed_l_pts_[0] = {(lv_value_precise_t)(kEyeCxL - 28), (lv_value_precise_t)kEyeCy};
    eye_closed_l_pts_[1] = {(lv_value_precise_t)kEyeCxL, (lv_value_precise_t)(kEyeCy - 14)};
    eye_closed_l_pts_[2] = {(lv_value_precise_t)(kEyeCxL + 28), (lv_value_precise_t)kEyeCy};
    eye_closed_r_pts_[0] = {(lv_value_precise_t)(kEyeCxR - 28), (lv_value_precise_t)kEyeCy};
    eye_closed_r_pts_[1] = {(lv_value_precise_t)kEyeCxR, (lv_value_precise_t)(kEyeCy - 14)};
    eye_closed_r_pts_[2] = {(lv_value_precise_t)(kEyeCxR + 28), (lv_value_precise_t)kEyeCy};
    left_eye_closed_ = make_closed_eye(eye_closed_l_pts_);
    right_eye_closed_ = make_closed_eye(eye_closed_r_pts_);

    // --- Sobrancelhas e boca: linhas, cobrindo a tela toda com coordenadas
    // absolutas (iguais às do mockup), assim não precisamos converter para
    // offsets relativos ao desenhar cada expressão.
    auto make_line = [&](lv_point_precise_t* pts, int n) {
        lv_obj_t* line = lv_line_create(face_container_);
        lv_obj_set_size(line, LV_HOR_RES, LV_VER_RES);
        lv_obj_set_pos(line, 0, 0);
        lv_obj_set_style_line_width(line, kBrowW, 0);
        lv_obj_set_style_line_rounded(line, true, 0);
        lv_obj_set_style_line_color(line, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(line, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(line, 0, 0);
        lv_line_set_points(line, pts, n);
        return line;
    };
    left_brow_ = make_line(brow_l_pts_, 3);
    right_brow_ = make_line(brow_r_pts_, 3);
    mouth_ = make_line(mouth_pts_, kMouthPts);
    lv_obj_set_style_line_width(mouth_, kMouthLineW, 0);

    // --- Decorações (escondidas por padrão; cada expressão liga a sua). ---
    auto make_dot = [&](int d, lv_color_t color) {
        lv_obj_t* o = lv_obj_create(face_container_);
        lv_obj_set_size(o, d, d);
        lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(o, color, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        return o;
    };
    lv_color_t white = lv_color_white();
    lv_color_t pink = lv_color_make(0xFF, 0x6F, 0xA8);
    lv_color_t blue = lv_color_make(0x6F, 0xC6, 0xFF);

    // Corações (Loving): 2 bolinhas em cima + 1 losango embaixo, por olho.
    heart_l_top1_ = make_dot(26, white);
    heart_l_top2_ = make_dot(26, white);
    heart_r_top1_ = make_dot(26, white);
    heart_r_top2_ = make_dot(26, white);
    auto make_diamond = [&]() {
        lv_obj_t* o = lv_obj_create(face_container_);
        lv_obj_set_size(o, 34, 34);
        lv_obj_set_style_radius(o, 4, 0);
        lv_obj_set_style_bg_color(o, white, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_transform_rotation(o, 450, 0);  // 45.0 graus (0.1deg/unidade)
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        return o;
    };
    heart_l_point_ = make_diamond();
    heart_r_point_ = make_diamond();

    tear_ = make_dot(14, blue);
    blush_l_ = make_dot(18, pink);
    blush_r_ = make_dot(18, pink);
    tongue_ = make_dot(20, pink);

    glasses_ = lv_obj_create(face_container_);
    lv_obj_set_size(glasses_, 176, 26);
    lv_obj_set_style_radius(glasses_, 8, 0);
    lv_obj_set_style_bg_color(glasses_, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(glasses_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(glasses_, 0, 0);
    lv_obj_align(glasses_, LV_ALIGN_CENTER, 0, 120 - kCy);
    lv_obj_add_flag(glasses_, LV_OBJ_FLAG_HIDDEN);

    zzz_label_ = lv_label_create(face_container_);
    lv_label_set_text(zzz_label_, "zZz");
    lv_obj_set_style_text_color(zzz_label_, lv_color_white(), 0);
    lv_obj_align(zzz_label_, LV_ALIGN_CENTER, kZzzOffsetX, kZzzOffsetY);

    face_widgets_created_ = true;
    // Aplica a expressão neutra "acordada" agora - a tela ainda está
    // escondida (face_container_ só aparece depois, em EnterFaceMode), então
    // isso não pisca. O SetSleeping(true) que roda logo em seguida (chamado
    // por UpdateFaceModeFromState ao entrar no modo rosto pela 1a vez, que é
    // sempre a partir de Idle) fecha os olhos de verdade. sleeping_ começa em
    // false para essa chamada não ser ignorada por "já estar aplicada".
    ApplyExpression(RobotExpression::kNeutral);
}

void RobotFaceDisplay::EnterFaceMode() {
    if (!face_widgets_created_) {
        CreateFaceWidgets();
    }
    face_mode_ = true;
    {
        DisplayLockGuard lock(this);
        lv_obj_move_foreground(face_container_);
        lv_obj_remove_flag(face_container_, LV_OBJ_FLAG_HIDDEN);
    }
    ScheduleNextBlink();
    ScheduleNextGaze();
}

void RobotFaceDisplay::ExitFaceMode() {
    face_mode_ = false;
    mouth_level_smoothed_ = 0.0f;
    {
        DisplayLockGuard lock(this);
        if (blink_timer_) { lv_timer_del(blink_timer_); blink_timer_ = nullptr; }
        if (blink_end_timer_) { lv_timer_del(blink_end_timer_); blink_end_timer_ = nullptr; }
        if (gaze_timer_) { lv_timer_del(gaze_timer_); gaze_timer_ = nullptr; }
        if (gaze_end_timer_) { lv_timer_del(gaze_end_timer_); gaze_end_timer_ = nullptr; }
        if (face_container_ != nullptr) {
            lv_obj_add_flag(face_container_, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

// Reaplica tamanho dos olhos (normal ou "atento") e posição das pupilas
// (centro + deslocamento do olhar). Só usado para o par de olhos "padrão";
// expressões com formato especial (Loving/Cool/Winking/etc.) são tratadas
// em ApplyExpression e restauradas via ApplyExpression() após piscar.
void RobotFaceDisplay::ApplyEyeGeometry() {
    DisplayLockGuard lock(this);
    if (!eyes_open_) {
        return;
    }
    int w = attentive_ ? kEyeWAttentive : kEyeW;
    int h = attentive_ ? kEyeHAttentive : kEyeH;
    lv_obj_set_size(left_eye_, w, h);
    lv_obj_set_size(right_eye_, w, h);
    lv_obj_align(left_eye_, LV_ALIGN_CENTER, kEyeCxL - kCx, kEyeCy - kCy);
    lv_obj_align(right_eye_, LV_ALIGN_CENTER, kEyeCxR - kCx, kEyeCy - kCy);
    lv_obj_align(left_pupil_, LV_ALIGN_CENTER, kEyeCxL - kCx + gaze_dx_, kPupilCy - kCy + gaze_dy_);
    lv_obj_align(right_pupil_, LV_ALIGN_CENTER, kEyeCxR - kCx + gaze_dx_, kPupilCy - kCy + gaze_dy_);
}

void RobotFaceDisplay::SetEyesOpen(bool open) {
    eyes_open_ = open;
    if (open) {
        {
            DisplayLockGuard lock(this);
            lv_obj_add_flag(left_eye_closed_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(right_eye_closed_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(left_eye_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(right_eye_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(left_pupil_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(right_pupil_, LV_OBJ_FLAG_HIDDEN);
        }
        gaze_dx_ = 0;
        gaze_dy_ = 0;
        ApplyEyeGeometry();
    } else {
        DisplayLockGuard lock(this);
        lv_obj_add_flag(left_eye_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(right_eye_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(left_pupil_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(right_pupil_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(left_eye_closed_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(right_eye_closed_, LV_OBJ_FLAG_HIDDEN);
    }
}

void RobotFaceDisplay::SetAttentive(bool attentive) {
    if (attentive_ == attentive) return;
    attentive_ = attentive;
    if (eyes_open_ && expression_ == RobotExpression::kNeutral) {
        ApplyEyeGeometry();
    }
}

void RobotFaceDisplay::ScheduleNextGaze() {
    if (gaze_timer_) lv_timer_del(gaze_timer_);
    uint32_t period = 1500 + (esp_random() % 2000);
    gaze_timer_ = lv_timer_create(GazeTimerCb, period, this);
    lv_timer_set_repeat_count(gaze_timer_, 1);
}

void RobotFaceDisplay::GazeTimerCb(lv_timer_t* timer) {
    auto self = static_cast<RobotFaceDisplay*>(lv_timer_get_user_data(timer));
    self->gaze_timer_ = nullptr;
    if (self->face_mode_ && !self->sleeping_ && self->eyes_open_ &&
        self->expression_ == RobotExpression::kNeutral) {
        self->gaze_dx_ = (int)(esp_random() % (2 * kGazeMaxDx + 1)) - kGazeMaxDx;
        self->gaze_dy_ = (int)(esp_random() % (2 * kGazeMaxDy + 1)) - kGazeMaxDy;
        self->ApplyEyeGeometry();
        if (self->gaze_end_timer_) lv_timer_del(self->gaze_end_timer_);
        self->gaze_end_timer_ = lv_timer_create(GazeEndTimerCb, 400 + (esp_random() % 400), self);
        lv_timer_set_repeat_count(self->gaze_end_timer_, 1);
    } else if (self->face_mode_ && !self->sleeping_) {
        self->ScheduleNextGaze();
    }
}

void RobotFaceDisplay::GazeEndTimerCb(lv_timer_t* timer) {
    auto self = static_cast<RobotFaceDisplay*>(lv_timer_get_user_data(timer));
    self->gaze_end_timer_ = nullptr;
    self->gaze_dx_ = 0;
    self->gaze_dy_ = 0;
    if (self->face_mode_ && !self->sleeping_ && self->eyes_open_ &&
        self->expression_ == RobotExpression::kNeutral) {
        self->ApplyEyeGeometry();
    }
    if (self->face_mode_ && !self->sleeping_) {
        self->ScheduleNextGaze();
    }
}

void RobotFaceDisplay::SetSleeping(bool sleeping) {
    if (sleeping == sleeping_ && face_mode_) return;
    sleeping_ = sleeping;
    if (sleeping_) {
        SetEyesOpen(false);
        DisplayLockGuard lock(this);
        lv_obj_add_flag(mouth_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(left_brow_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(right_brow_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(heart_l_top1_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(heart_l_top2_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(heart_l_point_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(heart_r_top1_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(heart_r_top2_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(heart_r_point_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(tear_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(blush_l_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(blush_r_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(tongue_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(glasses_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(zzz_label_, LV_OBJ_FLAG_HIDDEN);
    } else {
        {
            DisplayLockGuard lock(this);
            lv_obj_add_flag(zzz_label_, LV_OBJ_FLAG_HIDDEN);
        }
        // Restaura a expressão atual por completo (olhos, sobrancelha, boca,
        // decorações) em vez de só abrir os olhos no formato padrão.
        ApplyExpression(expression_);
        ScheduleNextBlink();
        ScheduleNextGaze();
    }
}

void RobotFaceDisplay::ScheduleNextBlink() {
    if (blink_timer_) lv_timer_del(blink_timer_);
    uint32_t period = 3000 + (esp_random() % 3000);
    blink_timer_ = lv_timer_create(BlinkTimerCb, period, this);
    lv_timer_set_repeat_count(blink_timer_, 1);
}

void RobotFaceDisplay::BlinkTimerCb(lv_timer_t* timer) {
    auto self = static_cast<RobotFaceDisplay*>(lv_timer_get_user_data(timer));
    self->blink_timer_ = nullptr;
    if (self->face_mode_ && !self->sleeping_) {
        self->SetEyesOpen(false);
        if (self->blink_end_timer_) lv_timer_del(self->blink_end_timer_);
        self->blink_end_timer_ = lv_timer_create(BlinkEndTimerCb, 130, self);
        lv_timer_set_repeat_count(self->blink_end_timer_, 1);
    }
}

void RobotFaceDisplay::BlinkEndTimerCb(lv_timer_t* timer) {
    auto self = static_cast<RobotFaceDisplay*>(lv_timer_get_user_data(timer));
    self->blink_end_timer_ = nullptr;
    if (self->face_mode_ && !self->sleeping_) {
        // Restaura a expressão atual (não só "olho aberto genérico"), para
        // preservar formatos assimétricos como Winking/Funny/Silly.
        self->ApplyExpression(self->expression_);
        self->ScheduleNextBlink();
    }
}

// ---------------------------------------------------------------------------
// Boca: desenhada como linha (curva ou "círculo" fechado), com um parâmetro
// de "abertura" que a fala anima continuamente por cima do formato de
// repouso da expressão atual - assim a boca se mexe em QUALQUER expressão.
// ---------------------------------------------------------------------------
void RobotFaceDisplay::RenderMouth(float openness) {
    DisplayLockGuard lock(this);
    if (mouth_is_circle_) {
        float r = mouth_cr_ + openness;
        if (r < 4) r = 4;
        for (int i = 0; i < kMouthPts; i++) {
            float ang = (2.0f * 3.14159265f * i) / (kMouthPts - 1);
            mouth_pts_[i].x = mouth_ccx_ + r * cosf(ang);
            mouth_pts_[i].y = mouth_ccy_ + r * 0.75f * sinf(ang);
        }
    } else {
        float cy = mouth_cy_ + openness;
        int half = kMouthPts / 2;
        for (int i = 0; i < kMouthPts; i++) {
            float t = (float)i / (kMouthPts - 1);
            float x = mouth_x0_ + (mouth_x1_ - mouth_x0_) * t;
            // Bézier quadrática simples entre (x0,y0)-(cx,cy)-(x1,y1).
            float y = (1 - t) * (1 - t) * mouth_y0_ + 2 * (1 - t) * t * cy + t * t * mouth_y1_;
            mouth_pts_[i].x = x;
            mouth_pts_[i].y = y;
        }
        (void)half;
    }
    lv_line_set_points(mouth_, mouth_pts_, kMouthPts);
}

// Chamado (na task de saída de áudio) a cada bloco de PCM realmente enviado
// ao alto-falante, com a amplitude média do bloco (0.0-1.0). Substitui a
// animação por sorteio: a boca agora reage de verdade ao volume da voz.
// Abre rápido (ataque) e fecha mais devagar (release), como um VU-meter,
// para não parecer nervoso/tremido.
void RobotFaceDisplay::OnAudioLevel(float level) {
    if (level > mouth_level_smoothed_) {
        mouth_level_smoothed_ = mouth_level_smoothed_ * 0.35f + level * 0.65f;
    } else {
        mouth_level_smoothed_ = mouth_level_smoothed_ * 0.8f + level * 0.2f;
    }
    if (!face_mode_ || sleeping_) {
        return;
    }
    // Limita a taxa de redesenho (a task de áudio pode chamar isto a cada
    // 20-30ms, mais rápido do que a tela precisa atualizar) para não
    // sobrecarregar o LVGL com redesenhos excessivos da boca.
    int64_t now = esp_timer_get_time();
    if (now - last_mouth_render_us_ < 60000) {
        return;
    }
    last_mouth_render_us_ = now;
    RenderMouth(mouth_level_smoothed_ * 36.0f);
}

// ---------------------------------------------------------------------------
// Expressões: mapeia as ~21 emoções que o app manda via SetEmotion() para um
// formato de olhos/sobrancelha/boca. Cada expressão define tudo do zero
// (o que não é usado fica escondido), então não há estado residual entre trocas.
// ---------------------------------------------------------------------------
namespace {
struct P { float x, y; };
}

void RobotFaceDisplay::ApplyExpression(RobotExpression expr) {
    expression_ = expr;
    DisplayLockGuard lock(this);

    // Esconde tudo que é "extra" por padrão; cada case liga o que precisa.
    lv_obj_add_flag(heart_l_top1_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(heart_l_top2_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(heart_l_point_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(heart_r_top1_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(heart_r_top2_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(heart_r_point_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(tear_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(blush_l_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(blush_r_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(tongue_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(glasses_, LV_OBJ_FLAG_HIDDEN);

    if (sleeping_) {
        // A cara "dormindo" (zZz + olhos fechados) já está montada por
        // SetSleeping(); aqui só guardamos qual expressão fica pendente
        // para quando acordar, sem tocar na aparência dos olhos.
        return;
    }
    lv_obj_set_style_opa(left_pupil_, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(right_pupil_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(left_eye_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(right_eye_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(left_pupil_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(right_pupil_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(left_eye_closed_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(right_eye_closed_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(left_brow_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(right_brow_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(mouth_, LV_OBJ_FLAG_HIDDEN);

    auto brow = [&](lv_point_precise_t* pts, P a, P c, P b) {
        pts[0].x = (lv_value_precise_t)a.x; pts[0].y = (lv_value_precise_t)a.y;
        pts[1].x = (lv_value_precise_t)c.x; pts[1].y = (lv_value_precise_t)c.y;
        pts[2].x = (lv_value_precise_t)b.x; pts[2].y = (lv_value_precise_t)b.y;
    };
    auto closed_line_for = [&](lv_obj_t* eye) {
        return (eye == left_eye_) ? left_eye_closed_ : right_eye_closed_;
    };
    auto closed_pts_for = [&](lv_obj_t* eye) {
        return (eye == left_eye_) ? eye_closed_l_pts_ : eye_closed_r_pts_;
    };
    auto eye_open = [&](lv_obj_t* eye, lv_obj_t* pupil, int cx, int cy, int w, int h, int pr,
                         bool hide_pupil = false) {
        lv_obj_add_flag(closed_line_for(eye), LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(eye, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(eye, w, h);
        lv_obj_align(eye, LV_ALIGN_CENTER, cx - kCx, cy - kCy);
        if (hide_pupil) {
            lv_obj_add_flag(pupil, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_set_size(pupil, pr * 2, pr * 2);
            lv_obj_align(pupil, LV_ALIGN_CENTER, cx - kCx, (cy + (h / 2 - pr) / 2) - kCy);
        }
    };
    auto eye_closed = [&](lv_obj_t* eye, lv_obj_t* pupil, int cx, int cy) {
        lv_obj_add_flag(eye, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(pupil, LV_OBJ_FLAG_HIDDEN);
        lv_point_precise_t* pts = closed_pts_for(eye);
        pts[0].x = (lv_value_precise_t)(cx - 28); pts[0].y = (lv_value_precise_t)cy;
        pts[1].x = (lv_value_precise_t)cx;        pts[1].y = (lv_value_precise_t)(cy - 14);
        pts[2].x = (lv_value_precise_t)(cx + 28); pts[2].y = (lv_value_precise_t)cy;
        lv_obj_t* line = closed_line_for(eye);
        lv_line_set_points(line, pts, 3);
        lv_obj_remove_flag(line, LV_OBJ_FLAG_HIDDEN);
    };
    auto mouth_curve = [&](float x0, float y0, float cx, float cy, float x1, float y1) {
        mouth_is_circle_ = false;
        mouth_x0_ = x0; mouth_y0_ = y0; mouth_cx_ = cx; mouth_cy_ = cy; mouth_x1_ = x1; mouth_y1_ = y1;
    };
    auto mouth_circle = [&](float ccx, float ccy, float r) {
        mouth_is_circle_ = true;
        mouth_ccx_ = ccx; mouth_ccy_ = ccy; mouth_cr_ = r;
    };

    switch (expr) {
    case RobotExpression::kNeutral:
        brow(brow_l_pts_, {46,98}, {70,98}, {94,98});
        brow(brow_r_pts_, {146,98}, {170,98}, {194,98});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy, kEyeW, kEyeH, kPupilR);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy, kEyeW, kEyeH, kPupilR);
        mouth_curve(100,206, 120,206, 140,206);
        break;

    case RobotExpression::kHappy:
        brow(brow_l_pts_, {44,102}, {70,88}, {96,102});
        brow(brow_r_pts_, {144,102}, {170,88}, {196,102});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy, kEyeW, kEyeH, kPupilR);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy, kEyeW, kEyeH, kPupilR);
        mouth_curve(90,206, 120,224, 150,206);
        break;

    case RobotExpression::kLaughing:
        brow(brow_l_pts_, {42,94}, {70,78}, {98,94});
        brow(brow_r_pts_, {142,94}, {170,78}, {198,94});
        eye_closed(left_eye_, left_pupil_, kEyeCxL, kEyeCy);
        eye_closed(right_eye_, right_pupil_, kEyeCxR, kEyeCy);
        mouth_curve(84,204, 120,232, 156,204);
        break;

    case RobotExpression::kFunny:
        brow(brow_l_pts_, {44,90}, {70,78}, {96,90});
        brow(brow_r_pts_, {146,98}, {170,102}, {194,102});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy - 4, kEyeW, kEyeH, kPupilR);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy, kEyeW, kEyeH, kPupilR);
        mouth_curve(94,204, 124,222, 158,200);
        break;

    case RobotExpression::kSad:
        brow(brow_l_pts_, {42,90}, {68,106}, {98,98});
        brow(brow_r_pts_, {198,90}, {172,106}, {142,98});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy + 4, kEyeW - 4, kEyeH - 4, kPupilR - 1);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 4, kEyeW - 4, kEyeH - 4, kPupilR - 1);
        mouth_curve(90,210, 120,200, 150,210);
        break;

    case RobotExpression::kAngry:
        brow(brow_l_pts_, {38,98}, {68,106}, {98,116});
        brow(brow_r_pts_, {202,98}, {172,106}, {142,116});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy + 2, kEyeW - 4, kEyeH - 4, kPupilR - 1);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 2, kEyeW - 4, kEyeH - 4, kPupilR - 1);
        mouth_curve(94,210, 120,200, 146,210);
        break;

    case RobotExpression::kCrying:
        brow(brow_l_pts_, {42,90}, {68,106}, {98,98});
        brow(brow_r_pts_, {198,90}, {172,106}, {142,98});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy + 4, kEyeW - 4, kEyeH - 4, kPupilR - 1);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 4, kEyeW - 4, kEyeH - 4, kPupilR - 1);
        mouth_curve(90,210, 120,200, 150,210);
        lv_obj_remove_flag(tear_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(tear_, LV_ALIGN_CENTER, 57 - kCx, 183 - kCy);
        break;

    case RobotExpression::kLoving:
        lv_obj_add_flag(left_eye_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(right_eye_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(left_pupil_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(right_pupil_, LV_OBJ_FLAG_HIDDEN);
        brow(brow_l_pts_, {46,98}, {70,98}, {94,98});
        brow(brow_r_pts_, {146,98}, {170,98}, {194,98});
        lv_obj_add_flag(left_brow_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(right_brow_, LV_OBJ_FLAG_HIDDEN);
        mouth_curve(94,206, 120,220, 146,206);
        {
            auto place_heart = [&](int cx, lv_obj_t* t1, lv_obj_t* t2, lv_obj_t* pt) {
                lv_obj_remove_flag(t1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(t2, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(pt, LV_OBJ_FLAG_HIDDEN);
                lv_obj_align(t1, LV_ALIGN_CENTER, cx - 15 - kCx, 120 - kCy);
                lv_obj_align(t2, LV_ALIGN_CENTER, cx + 15 - kCx, 120 - kCy);
                lv_obj_align(pt, LV_ALIGN_CENTER, cx - kCx, 140 - kCy);
            };
            place_heart(kEyeCxL, heart_l_top1_, heart_l_top2_, heart_l_point_);
            place_heart(kEyeCxR, heart_r_top1_, heart_r_top2_, heart_r_point_);
        }
        break;

    case RobotExpression::kEmbarrassed:
        brow(brow_l_pts_, {48,118}, {70,110}, {92,118});
        brow(brow_r_pts_, {148,118}, {170,110}, {192,118});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy + 4, kEyeW - 8, kEyeH - 8, kPupilR - 2);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 4, kEyeW - 8, kEyeH - 8, kPupilR - 2);
        mouth_curve(104,206, 120,212, 136,206);
        lv_obj_remove_flag(blush_l_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(blush_r_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(blush_l_, LV_ALIGN_CENTER, 38 - kCx, 168 - kCy);
        lv_obj_align(blush_r_, LV_ALIGN_CENTER, 202 - kCx, 168 - kCy);
        break;

    case RobotExpression::kSurprised:
        brow(brow_l_pts_, {38,84}, {70,66}, {102,84});
        brow(brow_r_pts_, {138,84}, {170,66}, {202,84});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy - 8, kEyeW + 8, kEyeH + 8, kPupilR + 1);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy - 8, kEyeW + 8, kEyeH + 8, kPupilR + 1);
        mouth_circle(120, 210, 14);
        break;

    case RobotExpression::kShocked:
        brow(brow_l_pts_, {34,78}, {68,78}, {102,78});
        brow(brow_r_pts_, {138,78}, {172,78}, {206,78});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy - 12, kEyeW + 16, kEyeH + 16, kPupilR - 5);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy - 12, kEyeW + 16, kEyeH + 16, kPupilR - 5);
        mouth_circle(120, 214, 18);
        break;

    case RobotExpression::kThinking:
        brow(brow_l_pts_, {38,94}, {70,74}, {102,88});
        brow(brow_r_pts_, {144,102}, {170,102}, {192,102});
        eye_open(left_eye_, left_pupil_, kEyeCxL - 12, kEyeCy - 14, kEyeW, kEyeH, kPupilR);
        eye_open(right_eye_, right_pupil_, kEyeCxR - 12, kEyeCy - 10, kEyeW, kEyeH, kPupilR);
        mouth_curve(100,204, 120,200, 140,204);
        break;

    case RobotExpression::kWinking:
        brow(brow_l_pts_, {42,118}, {70,114}, {98,118});
        brow(brow_r_pts_, {146,102}, {170,88}, {194,102});
        eye_closed(left_eye_, left_pupil_, kEyeCxL, kEyeCy);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy, kEyeW, kEyeH, kPupilR);
        mouth_curve(94,204, 120,218, 146,204);
        break;

    case RobotExpression::kCool:
        lv_obj_add_flag(left_eye_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(right_eye_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(left_pupil_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(right_pupil_, LV_OBJ_FLAG_HIDDEN);
        brow(brow_l_pts_, {38,106}, {70,106}, {102,106});
        brow(brow_r_pts_, {138,106}, {170,106}, {202,106});
        mouth_curve(98,204, 120,198, 142,204);
        lv_obj_remove_flag(glasses_, LV_OBJ_FLAG_HIDDEN);
        break;

    case RobotExpression::kRelaxed:
        brow(brow_l_pts_, {46,116}, {70,106}, {94,116});
        brow(brow_r_pts_, {146,116}, {170,106}, {194,116});
        eye_closed(left_eye_, left_pupil_, kEyeCxL, kEyeCy + 4);
        eye_closed(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 4);
        mouth_curve(102,204, 120,210, 138,204);
        break;

    case RobotExpression::kDelicious:
        brow(brow_l_pts_, {44,104}, {70,90}, {96,104});
        brow(brow_r_pts_, {144,104}, {170,90}, {196,104});
        eye_closed(left_eye_, left_pupil_, kEyeCxL, kEyeCy + 4);
        eye_closed(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 4);
        mouth_circle(120, 212, 20);
        break;

    case RobotExpression::kKiss:
        brow(brow_l_pts_, {48,118}, {70,110}, {92,118});
        brow(brow_r_pts_, {148,118}, {170,110}, {192,118});
        eye_closed(left_eye_, left_pupil_, kEyeCxL, kEyeCy + 6);
        eye_closed(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 6);
        mouth_circle(120, 210, 10);
        break;

    case RobotExpression::kConfident:
        brow(brow_l_pts_, {44,100}, {70,96}, {96,100});
        brow(brow_r_pts_, {144,96}, {170,96}, {196,104});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy + 2, kEyeW - 4, kEyeH - 6, kPupilR);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 2, kEyeW - 4, kEyeH - 6, kPupilR);
        mouth_curve(98,204, 120,196, 144,206);
        break;

    case RobotExpression::kSleepy2:
        brow(brow_l_pts_, {42,110}, {70,110}, {100,110});
        brow(brow_r_pts_, {140,110}, {170,110}, {198,110});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy, kEyeW, kEyeH, kPupilR);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy, kEyeW, kEyeH, kPupilR);
        lv_obj_set_style_opa(left_pupil_, LV_OPA_60, 0);
        lv_obj_set_style_opa(right_pupil_, LV_OPA_60, 0);
        mouth_curve(100,206, 120,206, 140,206);
        break;

    case RobotExpression::kSilly:
        brow(brow_l_pts_, {40,86}, {70,72}, {100,88});
        brow(brow_r_pts_, {148,110}, {170,118}, {196,118});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy - 8, kEyeW + 4, kEyeH + 4, kPupilR);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy + 6, kEyeW - 12, kEyeH - 12, kPupilR - 2);
        mouth_curve(88,206, 120,228, 162,200);
        lv_obj_remove_flag(tongue_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(tongue_, LV_ALIGN_CENTER, 122 - kCx, 218 - kCy);
        break;

    case RobotExpression::kConfused:
        brow(brow_l_pts_, {38,82}, {70,64}, {102,82});
        brow(brow_r_pts_, {146,106}, {170,110}, {194,110});
        eye_open(left_eye_, left_pupil_, kEyeCxL, kEyeCy - 6, kEyeW, kEyeH, kPupilR);
        eye_open(right_eye_, right_pupil_, kEyeCxR, kEyeCy, kEyeW, kEyeH, kPupilR);
        lv_obj_align(left_pupil_, LV_ALIGN_CENTER, kEyeCxL - kCx + 8, kPupilCy - kCy - 6);
        lv_obj_align(right_pupil_, LV_ALIGN_CENTER, kEyeCxR - kCx - 8, kPupilCy - kCy);
        mouth_curve(94,206, 120,212, 120,206);
        break;
    }

    RenderMouth(speaking_ ? 8 : 0);
}

void RobotFaceDisplay::UpdateFaceModeFromState() {
    DeviceState state = Application::GetInstance().GetDeviceState();
    // kDeviceStateConnecting aqui é só a reabertura do canal de áudio com o
    // servidor (ex: ao apertar o botão de escuta) - não é desconexão de Wi-Fi.
    // Mantemos o rosto ativo (já "acordado") para não piscar a UI antiga.
    bool want_face = (state == kDeviceStateIdle ||
                       state == kDeviceStateConnecting ||
                       state == kDeviceStateListening ||
                       state == kDeviceStateSpeaking);

    if (want_face && !face_mode_) {
        EnterFaceMode();
    } else if (!want_face && face_mode_) {
        ExitFaceMode();
    }

    if (face_mode_) {
        SetSleeping(state == kDeviceStateIdle);
        SetAttentive(state == kDeviceStateListening);
        bool was_speaking = speaking_;
        speaking_ = (state == kDeviceStateSpeaking);
        if (was_speaking && !speaking_) {
            // Saiu de "falando": fecha a boca. Não precisa de folga/timer -
            // a boca só se mexe quando Write() manda áudio de verdade, então
            // uma pausa breve entre frases simplesmente não gera chamadas
            // (a boca fica parada, não "trava" no meio de um movimento).
            mouth_level_smoothed_ = 0.0f;
            RenderMouth(0);
        }
    }
}

void RobotFaceDisplay::SetStatus(const char* status) {
    UpdateFaceModeFromState();
    if (face_mode_) {
        // Enquanto o rosto está ativo, não mostramos texto/ícones/hora.
        return;
    }
    SpiLcdDisplay::SetStatus(status);
}

void RobotFaceDisplay::SetChatMessage(const char* role, const char* content) {
    if (face_mode_) {
        return;
    }
    SpiLcdDisplay::SetChatMessage(role, content);
}

void RobotFaceDisplay::SetEmotion(const char* emotion) {
    if (!face_mode_) {
        SpiLcdDisplay::SetEmotion(emotion);
        return;
    }
    if (!face_widgets_created_ || sleeping_) {
        return;  // a expressão será aplicada quando acordar (ApplyExpression usa expression_)
    }
    RobotExpression e = RobotExpression::kNeutral;
    if (strcmp(emotion, "happy") == 0) e = RobotExpression::kHappy;
    else if (strcmp(emotion, "laughing") == 0) e = RobotExpression::kLaughing;
    else if (strcmp(emotion, "funny") == 0) e = RobotExpression::kFunny;
    else if (strcmp(emotion, "sad") == 0) e = RobotExpression::kSad;
    else if (strcmp(emotion, "angry") == 0) e = RobotExpression::kAngry;
    else if (strcmp(emotion, "crying") == 0) e = RobotExpression::kCrying;
    else if (strcmp(emotion, "loving") == 0) e = RobotExpression::kLoving;
    else if (strcmp(emotion, "embarrassed") == 0) e = RobotExpression::kEmbarrassed;
    else if (strcmp(emotion, "surprised") == 0) e = RobotExpression::kSurprised;
    else if (strcmp(emotion, "shocked") == 0) e = RobotExpression::kShocked;
    else if (strcmp(emotion, "thinking") == 0) e = RobotExpression::kThinking;
    else if (strcmp(emotion, "winking") == 0) e = RobotExpression::kWinking;
    else if (strcmp(emotion, "cool") == 0) e = RobotExpression::kCool;
    else if (strcmp(emotion, "relaxed") == 0) e = RobotExpression::kRelaxed;
    else if (strcmp(emotion, "delicious") == 0) e = RobotExpression::kDelicious;
    else if (strcmp(emotion, "kissy") == 0) e = RobotExpression::kKiss;
    else if (strcmp(emotion, "confident") == 0) e = RobotExpression::kConfident;
    else if (strcmp(emotion, "sleepy") == 0) e = RobotExpression::kSleepy2;
    else if (strcmp(emotion, "silly") == 0) e = RobotExpression::kSilly;
    else if (strcmp(emotion, "confused") == 0) e = RobotExpression::kConfused;
    else e = RobotExpression::kNeutral;  // "neutral" e desconhecidos
    ApplyExpression(e);
}
