/*
 * Copyright 2011-2022 Arx Libertatis Team (see the AUTHORS file)
 *
 * This file is part of Arx Libertatis.
 *
 * Arx Libertatis is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Arx Libertatis is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Arx Libertatis.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "input/Gamepad.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

#include <SDL.h>

#include "input/Keyboard.h"
#include "io/log/Logger.h"

Gamepad g_gamepad;

namespace {

constexpr float StickDeadZone = 0.24f;
constexpr float WalkThreshold = 0.35f;
constexpr float SneakThreshold = 0.65f;
constexpr float DirectionSettleTime = 0.06f; // Two D-pad directions are never pressed at exactly the same time
constexpr float StrokeTime = 0.09f;
constexpr float RuneEndTime = 0.45f;

//! Dead zone around the center, then growing smoothly up to 1
Vec2f applyDeadZone(Vec2f stick) {
	float length = std::sqrt(stick.x * stick.x + stick.y * stick.y);
	if(length < StickDeadZone) {
		return Vec2f(0.f);
	}
	return stick / length * std::min((length - StickDeadZone) / (0.97f - StickDeadZone), 1.f);
}

const char * const buttonNames[Gamepad::ButtonCount] = {
	"a", "b", "x", "y", "lb", "rb", "lt", "rt", "back", "start", "l3", "r3", "up", "down", "left", "right"
};

} // anonymous namespace

/*!
 * For automated tests: ARX_PAD_SCRIPT="ms:name:duration,..." presses buttons at the given times.
 * "aim" looks at the closest object, "aimsmall" at the closest one that fits into the inventory. The sticks are named lsup, lsdown, lsleft, lsright, rsup, rsdown, rsleft and rsright.
 */
void Gamepad::readScript() {
	
	m_scriptLoaded = true;
	
	const char * script = std::getenv("ARX_PAD_SCRIPT");
	if(!script) {
		return;
	}
	
	std::istringstream iss(script);
	std::string entry;
	while(std::getline(iss, entry, ',')) {
		size_t first = entry.find(':');
		size_t second = entry.find(':', first + 1);
		if(first == std::string::npos || second == std::string::npos) {
			continue;
		}
		float start = float(std::atof(entry.substr(0, first).c_str())) * 0.001f;
		float duration = float(std::atof(entry.substr(second + 1).c_str())) * 0.001f;
		m_script.push_back({ entry.substr(first + 1, second - first - 1), start, start + duration });
	}
	
}

void Gamepad::readButtons(float seconds) {
	
	m_now.fill(false);
	m_leftStick = m_rightStick = Vec2f(0.f);
	
	if(!m_scriptLoaded) {
		readScript();
	}
	
	m_aim = m_aimSmall = false;
	for(const ScriptedPress & press : m_script) {
		if(m_time < press.start || m_time >= press.end) {
			continue;
		}
		m_aim = m_aim || press.name == "aim";
		m_aimSmall = m_aimSmall || press.name == "aimsmall";
		for(size_t i = 0; i < ButtonCount; i++) {
			m_now[i] = m_now[i] || press.name == buttonNames[i];
		}
		if(press.name.size() > 2 && press.name.compare(1, 1, "s") == 0) {
			Vec2f & stick = (press.name[0] == 'l') ? m_leftStick : m_rightStick;
			std::string side = press.name.substr(2);
			stick += Vec2f(float(side == "right") - float(side == "left"), float(side == "down") - float(side == "up"));
		}
	}
	m_connected = !m_script.empty();
	
	auto device = static_cast<SDL_GameController *>(m_device);
	if(device && !SDL_GameControllerGetAttached(device)) {
		LogInfo << "Controller disconnected";
		SDL_GameControllerClose(device);
		m_device = device = nullptr;
		m_searchTime = 0.f;
	}
	
	if(!device) {
		m_searchTime -= seconds;
		if(m_searchTime <= 0.f) {
			m_searchTime = 1.f;
			if(!SDL_WasInit(SDL_INIT_GAMECONTROLLER) && SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) < 0) {
				LogWarning << "Could not initialize controller support: " << SDL_GetError();
				m_searchTime = 1e9f;
				return;
			}
			for(int i = 0; i < SDL_NumJoysticks() && !device; i++) {
				if(SDL_IsGameController(i)) {
					m_device = device = SDL_GameControllerOpen(i);
				}
			}
			if(device) {
				LogInfo << "Using controller: " << SDL_GameControllerName(device);
			}
		}
	}
	
	if(!device) {
		return;
	}
	m_connected = true;
	
	auto button = [&](Button to, SDL_GameControllerButton from) {
		m_now[to] = m_now[to] || SDL_GameControllerGetButton(device, from);
	};
	button(A, SDL_CONTROLLER_BUTTON_A);
	button(B, SDL_CONTROLLER_BUTTON_B);
	button(X, SDL_CONTROLLER_BUTTON_X);
	button(Y, SDL_CONTROLLER_BUTTON_Y);
	button(LB, SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
	button(RB, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
	button(Back, SDL_CONTROLLER_BUTTON_BACK);
	button(Start, SDL_CONTROLLER_BUTTON_START);
	button(LeftStick, SDL_CONTROLLER_BUTTON_LEFTSTICK);
	button(RightStick, SDL_CONTROLLER_BUTTON_RIGHTSTICK);
	button(Up, SDL_CONTROLLER_BUTTON_DPAD_UP);
	button(Down, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
	button(Left, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
	button(Right, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
	
	auto axis = [&](SDL_GameControllerAxis from) {
		return float(SDL_GameControllerGetAxis(device, from)) / 32767.f;
	};
	// Different thresholds for pressing and releasing so that the trigger does not flutter
	m_now[LT] = m_now[LT] || axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) > (m_before[LT] ? 0.25f : 0.4f);
	m_now[RT] = m_now[RT] || axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > (m_before[RT] ? 0.25f : 0.4f);
	
	m_leftStick += applyDeadZone(Vec2f(axis(SDL_CONTROLLER_AXIS_LEFTX), axis(SDL_CONTROLLER_AXIS_LEFTY)));
	m_rightStick += applyDeadZone(Vec2f(axis(SDL_CONTROLLER_AXIS_RIGHTX), axis(SDL_CONTROLLER_AXIS_RIGHTY)));
	
}

void Gamepad::setContext(Context context) {
	
	if(m_context == context) {
		return;
	}
	
	// Holding X continues from looking around into drawing runes and back
	bool magic = (context == Magic || m_context == Magic);
	m_context = context;
	if(!magic) {
		m_masked = m_now;
	}
	
	m_direction = Vec2i(0);
	m_lastStroke = 0;
	m_strokes.clear();
	m_strokeProgress = m_strokeIdle = 0.f;
	m_rune.clear();
	m_drawing = false;
	
}

Vec2i Gamepad::direction() const {
	return Vec2i(int(held(Right)) - int(held(Left)), int(held(Down)) - int(held(Up)));
}

std::string Gamepad::takeRune() {
	std::string rune;
	rune.swap(m_finishedRune);
	return rune;
}

void Gamepad::updateRune(float seconds, float size) {
	
	Vec2i current = direction();
	if(current != m_direction) {
		m_direction = current;
		m_directionTime = 0.f;
	} else {
		m_directionTime += seconds;
	}
	
	if(m_directionTime >= DirectionSettleTime) {
		// Numpad digit: 7 8 9 / 4 5 6 / 1 2 3
		char digit = char('5' + current.x - 3 * current.y);
		if(digit != '5' && digit != m_lastStroke) {
			if(m_rune.empty()) {
				m_finishedRune.clear();
			}
			m_rune += digit;
			m_strokes.push_back(current);
		}
		m_lastStroke = digit;
	}
	
	if(!m_strokes.empty()) {
		float step = std::min(seconds / StrokeTime, 1.f - m_strokeProgress);
		m_pointer += Vec2f(m_strokes.front()) * size * step;
		m_strokeProgress += step;
		m_drawing = true;
		m_strokeIdle = 0.f;
		if(m_strokeProgress >= 0.999f) {
			m_strokes.erase(m_strokes.begin());
			m_strokeProgress = 0.f;
		}
	} else if(m_drawing) {
		m_strokeIdle = (current == Vec2i(0)) ? m_strokeIdle + seconds : 0.f;
		if(m_strokeIdle >= RuneEndTime) {
			m_drawing = false;
			m_finishedRune.swap(m_rune);
			m_rune.clear();
		}
	}
	
}

void Gamepad::update(float seconds, Vec2f windowSize) {
	
	seconds = std::min(seconds, 0.1f);
	m_time = float(SDL_GetTicks()) * 0.001f;
	
	m_before = m_now;
	m_wasMasked = m_masked;
	m_oldActions = m_actions;
	
	readButtons(seconds);
	
	for(size_t i = 0; i < ButtonCount; i++) {
		m_masked[i] = m_masked[i] && m_now[i];
	}
	
	if(m_leftStick != Vec2f(0.f) || m_rightStick != Vec2f(0.f)
	   || std::find(m_now.begin(), m_now.end(), true) != m_now.end()) {
		m_active = true;
	}
	
	m_actions.fill(false);
	m_look = Vec2f(0.f);
	m_step = Vec2i(0);
	m_pointerMoved = false;
	
	if(m_context == Look || m_context == Magic) {
		m_actions[CONTROLS_CUST_WALKFORWARD] = m_leftStick.y < -WalkThreshold;
		m_actions[CONTROLS_CUST_WALKBACKWARD] = m_leftStick.y > WalkThreshold;
		m_actions[CONTROLS_CUST_STRAFELEFT] = m_leftStick.x < -WalkThreshold;
		m_actions[CONTROLS_CUST_STRAFERIGHT] = m_leftStick.x > WalkThreshold;
		m_actions[CONTROLS_CUST_MAGICMODE] = held(X);
		m_actions[CONTROLS_CUST_ACTION] = held(RT);
	}
	
	if(m_context == Look) {
		
		float push = std::sqrt(m_leftStick.x * m_leftStick.x + m_leftStick.y * m_leftStick.y);
		m_actions[CONTROLS_CUST_STEALTHMODE] = push > 0.f && push < SneakThreshold;
		m_actions[CONTROLS_CUST_JUMP] = held(LT);
		m_actions[CONTROLS_CUST_WEAPON] = held(B) && !m_carrying;
		m_latched = m_latched && m_carrying && !pressed(A);
		m_actions[CONTROLS_CUST_ACTION] = m_actions[CONTROLS_CUST_ACTION] || m_latched;
		m_actions[CONTROLS_CUST_PRECAST1] = held(Y);
		m_actions[CONTROLS_CUST_CROUCH] = held(LeftStick);
		m_actions[CONTROLS_CUST_CROUCHTOGGLE] = held(RightStick);
		m_actions[CONTROLS_CUST_DRINKPOTIONLIFE] = held(LB);
		m_actions[CONTROLS_CUST_DRINKPOTIONMANA] = held(RB);
		m_actions[CONTROLS_CUST_TORCH] = held(Up);
		m_actions[CONTROLS_CUST_MINIMAP] = held(Down);
		m_precast = false;
		
		// Slow near the center for aiming, fast at the edge for turning around
		float bend = std::sqrt(m_rightStick.x * m_rightStick.x + m_rightStick.y * m_rightStick.y);
		m_look = m_rightStick * (0.25f + 0.75f * bend * bend) * Vec2f(190.f, 120.f) * seconds;
		
	} else if(m_context == Cursor) {
		
		m_pressTime = held(A) ? m_pressTime + seconds : m_pressTime;
		if(pressed(A)) {
			m_pressTime = 0.f;
			m_latched = false; // Puts down what was in the hand
			m_actions[CONTROLS_CUST_ACTION] = !m_carrying;
		} else if(held(A)) {
			m_actions[CONTROLS_CUST_ACTION] = m_oldActions[CONTROLS_CUST_ACTION];
		} else {
			if(released(A) && m_carrying && m_oldActions[CONTROLS_CUST_ACTION] && m_pressTime < 0.3f) {
				m_latched = true;
			}
			m_latched = m_latched && m_carrying;
			m_actions[CONTROLS_CUST_ACTION] = m_latched;
		}
		m_actions[CONTROLS_CUST_USE] = held(X);
		m_actions[CONTROLS_CUST_PREVIOUS] = held(LB);
		m_actions[CONTROLS_CUST_NEXT] = held(RB);
		
	} else if(m_context == Magic) {
		
		// Y keeps the spell for later instead of casting it now
		m_precast = m_precast || held(Y);
		m_actions[CONTROLS_CUST_STEALTHMODE] = m_precast;
		updateRune(seconds, windowSize.y * 0.09f);
		m_actions[CONTROLS_CUST_ACTION] = m_actions[CONTROLS_CUST_ACTION] || m_drawing;
		
	}
	
	if(m_context != Look) {
		
		Vec2f move = m_rightStick;
		if(m_context != Magic) {
			move += m_leftStick;
		}
		if(move != Vec2f(0.f)) {
			float bend = std::min(std::sqrt(move.x * move.x + move.y * move.y), 1.f);
			m_pointer += move * (0.3f + 0.7f * bend) * windowSize.y * 0.95f * seconds;
			m_pointerMoved = true;
		}
		
	}
	
	if(m_context == Menu || m_context == Cursor) {
		Vec2i current = direction();
		if(current == Vec2i(0)) {
			m_repeat = 0.f;
		} else {
			if(m_repeat <= 0.f) {
				bool first = !(m_before[Up] || m_before[Down] || m_before[Left] || m_before[Right]);
				m_step = current;
				m_repeat = first ? 0.4f : 0.13f;
			}
			m_repeat -= seconds;
		}
	}
	
	m_pointer.x = std::clamp(m_pointer.x, 0.f, std::max(windowSize.x - 1.f, 0.f));
	m_pointer.y = std::clamp(m_pointer.y, 0.f, std::max(windowSize.y - 1.f, 0.f));
	
}

bool Gamepad::key(int keyId) const {
	
	if(keyId == Keyboard::Key_Escape) {
		return held(Start) || (m_context == Menu && held(B));
	}
	
	if(m_context == Menu) {
		if(keyId == Keyboard::Key_LeftArrow) {
			return held(Left);
		}
		if(keyId == Keyboard::Key_RightArrow) {
			return held(Right);
		}
		if(keyId == Keyboard::Key_UpArrow) {
			return held(Up);
		}
		if(keyId == Keyboard::Key_DownArrow) {
			return held(Down);
		}
	}
	
	return false;
}
