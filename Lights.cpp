/*
 * Copyright (C) 2019 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "Lights.h"

#include <android-base/logging.h>
#include <log/log.h>
#include <unistd.h>
#include <errno.h>
#include <cutils/properties.h>

//xml parse
#include <tinyxml2.h>

#include <aidl/android/hardware/light/LightType.h>
#include <aidl/android/hardware/light/FlashMode.h>

#define XML_DISPLAY "vendor/etc/display_settings.xml"

using namespace std;

namespace aidl {
namespace android {
namespace hardware {
namespace light {

const char* getDriverPath(LightType type) {
    switch (type) {
        case LightType::BACKLIGHT:
            return "/sys/class/backlight/backlight/brightness";
        case LightType::BUTTONS:
            return "/sys/class/leds/button-backlight/brightness";
        case LightType::BATTERY:
        case LightType::NOTIFICATIONS:
        case LightType::ATTENTION:
            return "/sys/class/leds";
        case LightType::BLUETOOTH:
        case LightType::WIFI:
        case LightType::MICROPHONE:
        case LightType::KEYBOARD:
        default:
            return "/not_supported";
    }
}

static int access_rgb() {
    std::string led_path(getDriverPath(LightType::NOTIFICATIONS));
    if (access((led_path + "/led_r/brightness").c_str(), F_OK) < 0)
        return -errno;
    if (access((led_path + "/led_g/brightness").c_str(), F_OK) < 0)
        return -errno;
    if (access((led_path + "/led_b/brightness").c_str(), F_OK) < 0)
        return -errno;
    return 0;
}

static int access_rgb_blink() {
    std::string led_path(getDriverPath(LightType::NOTIFICATIONS));
    if (access((led_path + "/led_r/blink").c_str(), F_OK) < 0)
        return -errno;
    if (access((led_path + "/led_g/blink").c_str(), F_OK) < 0)
        return -errno;
    if (access((led_path + "/led_b/blink").c_str(), F_OK) < 0)
        return -errno;
    return 0;
}

static int access_backlight() {
    std::string backlight_path(getDriverPath(LightType::BACKLIGHT));
    ALOGV("backlight_path: %s", backlight_path.c_str());
    if (access(backlight_path.c_str(), F_OK) < 0) {
        ALOGE("error: %s", strerror(errno));
        return -errno;
    }
    return 0;
}

static int init_display_backlight_path(vector<BacklightPath*> *vector) {
    bool identifier = true;
    tinyxml2::XMLDocument doc;
    doc.LoadFile(XML_DISPLAY);
    tinyxml2::XMLElement *root = doc.RootElement();
    if (root == nullptr) {
        ALOGE("Display_settings.xml is not exist!");
        return 0;
    }
    for (tinyxml2::XMLElement* node = root->FirstChildElement(); node != nullptr; node = node->NextSiblingElement()) {
        const char* name = node->Name();
        const char* value = node->GetText();
        if (!strcmp(name, "config")) {
            const char* config_identifier = node->Attribute("identifier");
            ALOGI("display_settings config identifier = %d", identifier);
            if (!strcmp(config_identifier, "0")) {
                identifier = true;
            } else {
                identifier = false;
            }
        }
        if (!strcmp(name, "display")) {
            char *local_id = (char*)node->Attribute("name");
            char *path_backlight = (char*)node->Attribute("backlightPath");
            int physic_id = 0;
            physic_id = atoi(local_id + (identifier ? strlen("local:") : strlen("port:")));
            if (access(path_backlight, F_OK) < 0) {
                continue;
            }
            ALOGI("local_id = %s, backlight_path = %s, physic_id = %d", local_id, path_backlight, physic_id);
            BacklightPath *backlightpath = new BacklightPath();
            backlightpath->physic_id = physic_id;
            strcpy(backlightpath->backlight_path, path_backlight);
            vector->push_back(backlightpath);
        }
        ALOGV("name = %s, value = %s", name, value);
    }
    bool havePrimary = false;
    for (auto i = vector->begin(); i != vector->end(); i++) {
        if ((*i)->physic_id == 0) {
            ALOGV("have primary display, don't add default backlight!");
            havePrimary = true;
        }
    }
    if (!havePrimary && access_backlight() == 0) {
        BacklightPath *backlightpath = new BacklightPath();
        backlightpath->physic_id = 0;
        strcpy(backlightpath->backlight_path, getDriverPath(LightType::BACKLIGHT));
        vector->push_back(backlightpath);
    }
    return 0;
}

static int write_int(const char* path, int value) {
    int fd;

    fd = open(path, O_RDWR);
    if (fd >= 0) {
        char buf[20];
        int bytes = snprintf(buf, sizeof(buf), "%d\n", value);
        ssize_t amt = write(fd, buf, (size_t)bytes);
        close(fd);
        return amt == -1? -errno : 0;
    } else {
        ALOGE("write_int() failed to open %s:%s\n", path, strerror(errno));
        return -errno;
    }
}

static int user_gamma_correction(int linear_brightness) {
//Gamma = 0.4
    static const int gamma_map[256] = {
          1,  13,  20,  26,  31,  36,  40,  44,  48,  52,  55,  58,  61,  64,  67,  70,  // 0-15
         72,  75,  77,  80,  82,  84,  86,  88,  90,  92,  94,  96,  98, 100, 102, 103,  // 16-31
        105, 107, 108, 110, 111, 113, 114, 116, 117, 119, 120, 121, 123, 124, 125, 126,  // 32-47
        128, 129, 130, 131, 132, 133, 135, 136, 137, 138, 139, 140, 141, 142, 143, 144,  // 48-63
        145, 146, 147, 148, 149, 150, 151, 151, 152, 153, 154, 155, 156, 157, 158, 158,  // 64-79
        159, 160, 161, 162, 162, 163, 164, 165, 165, 166, 167, 168, 168, 169, 170, 171,  // 80-95
        171, 172, 173, 173, 174, 175, 175, 176, 177, 177, 178, 179, 179, 180, 181, 181,  // 96-111
        182, 183, 183, 184, 184, 185, 186, 186, 187, 187, 188, 189, 189, 190, 190, 191,  // 112-127
        192, 192, 193, 193, 194, 194, 195, 195, 196, 196, 197, 197, 198, 198, 199, 199,  // 128-143
        200, 200, 201, 201, 202, 202, 203, 203, 204, 204, 205, 205, 206, 206, 207, 207,  // 144-159
        208, 208, 209, 209, 210, 210, 210, 211, 211, 212, 212, 213, 213, 214, 214, 214,  // 160-175
        215, 215, 216, 216, 217, 217, 217, 218, 218, 219, 219, 219, 220, 220, 221, 221,  // 176-191
        221, 222, 222, 223, 223, 223, 224, 224, 225, 225, 225, 226, 226, 226, 227, 227,  // 192-207
        228, 228, 228, 229, 229, 229, 230, 230, 230, 231, 231, 232, 232, 232, 233, 233,  // 208-223
        233, 234, 234, 234, 235, 235, 235, 236, 236, 236, 237, 237, 237, 238, 238, 238,  // 224-239
        239, 239, 239, 240, 240, 240, 241, 241, 241, 242, 242, 242, 243, 243, 243, 244,  // 240-255
    };

    if (linear_brightness < 0) linear_brightness = 0;
    if (linear_brightness > 255) linear_brightness = 255;

    return gamma_map[linear_brightness];
}

static int state2brightbess(const HwLightState& state) {
    int color = state.color;
    int r = (color >> 16) & 0xff;
    int g = (color >> 8) & 0xff;
    int b = color & 0xff;
    int linear_brightness = ((77 * r) + (150 * g) + (29 * b)) >> 8;

    return user_gamma_correction(linear_brightness);
}

static int setLightFromType(LightType type,const char* path, const HwLightState& state) {
    int err = 0;
    switch (type) {
        case LightType::BACKLIGHT:
        case LightType::BUTTONS: {
            int brightness = state2brightbess(state);
            ALOGE("type == BACKLIGHT & BUTTONS, brightness = %d, path = %s", brightness, path);
            err = write_int(path, brightness);
            break;
        }
        case LightType::BATTERY:
        case LightType::NOTIFICATIONS:
        case LightType::ATTENTION: {
            int red, green, blue;
            int blink;
            int onMS, offMS;
            unsigned int colorRGB;
            std::string led_path(getDriverPath(type));

            switch (state.flashMode) {
                case FlashMode::TIMED: {
                    onMS = state.flashOnMs;
                    offMS = state.flashOffMs;
                    break;
                }
                case FlashMode::NONE:
                case FlashMode::HARDWARE:
                default: {
                    onMS = 0;
                    offMS = 0;
                    break;
                }
            }
            colorRGB = state.color;
            red = (colorRGB >> 16) & 0xFF;
            green = (colorRGB >> 8) & 0xFF;
            blue = colorRGB & 0xFF;
            if (onMS > 0 && offMS > 0) {
                if (onMS == offMS) blink = 2;
                else blink = 1;
            } else {
                blink = 0;
            }
            if (blink) {
                if (red) {
                    if (write_int((led_path + "/led_r/blink").c_str(), blink)) {
                        err = write_int((led_path + "/led_r/brightness").c_str(), 0);
                    }
                }
                if (green) {
                    if (write_int((led_path + "/led_g/blink").c_str(), blink)) {
                        err = write_int((led_path + "/led_g/brightness").c_str(), 0);
                    }
                }
                if (blue) {
                    if (write_int((led_path + "/led_b/blink").c_str(), blink)) {
                        err = write_int((led_path + "/led_b/brightness").c_str(), 0);
                    }
                }
            } else {
                err = write_int((led_path + "/led_r/brightness").c_str(), red);
                err = write_int((led_path + "/led_g/brightness").c_str(), green);
                err = write_int((led_path + "/led_b/brightness").c_str(), blue);
            }
            break;
        }
        default:
            break;
    }
    if (err != 0) {
        ALOGE("Failed to setLightState: %d", err);
        return err;
    }
    return 0;
}

ndk::ScopedAStatus Lights::setLightState(int id, const HwLightState& state) {
    ALOGV("Lights setting state for id=%d to color:%x", id, state.color);
    LightType type;
    int err = -1;
    char *path;
    std::vector<HwLight>::iterator it = _lights.begin();
    for (; it != _lights.end(); ++it) {
        if (it->id == id) {
            type = it->type;
            err = 0;
            break;
        }
    }
    if (err != 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    // Set lights.
    for (auto i = _backlights.begin(); i != _backlights.end(); i++) {
        if ((*i)->physic_id == id) {
            path = const_cast<char*>((*i)->backlight_path);
            break;
        }
    }
    err = setLightFromType(type, path, state);
    if (err == 0) {
        return ndk::ScopedAStatus::ok();
    }
    return ndk::ScopedAStatus::fromServiceSpecificError(err);
}

ndk::ScopedAStatus Lights::getLights(std::vector<HwLight>* lights) {
    ALOGI("Lights reporting supported lights");
    _lights.clear();
    for (auto i = _backlights.begin(); i != _backlights.end(); i++) {
        delete *i;
    }
    _backlights.clear();
    init_display_backlight_path(&_backlights);
    for (auto i = _backlights.begin(); i != _backlights.end(); i++) {
        addLight(0, LightType::BACKLIGHT, (*i)->physic_id);
    }
    if (access_rgb() == 0) {
        addLight(0, LightType::BATTERY);
    }
    if (access_rgb_blink() == 0) {
        addLight(0, LightType::NOTIFICATIONS);
    }
    for (auto i = _lights.begin(); i != _lights.end(); i++) {
        lights->push_back(*i);
    }
    return ndk::ScopedAStatus::ok();
}

void Lights::addLight(int const ordinal, LightType const type) {
    ALOGI("addLight: %s", getDriverPath(type));
    HwLight light{};
    light.id = _lights.size();
    light.ordinal = ordinal;
    light.type = type;
    _lights.emplace_back(light);
}

void Lights::addLight(int const ordinal, LightType const type, int id) {
    ALOGI("addLight: type = %hhd, ordinal = %d, id = %d", type, ordinal, id);
    HwLight light{};
    light.id = id;
    light.ordinal = ordinal;
    light.type = type;
    _lights.emplace_back(light);
}

}  // namespace light
}  // namespace hardware
}  // namespace android
}  // namespace aidl
