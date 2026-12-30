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

#ifndef ARX_INPUT_GAMEPAD_H
#define ARX_INPUT_GAMEPAD_H

#include <array>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/Config.h"
#include "math/Vector.h"
#include "math/Types.h"

/*!
 * Controller support, laid out like the original Xbox version of the game.
 *
 * What a button does depends on what the player is doing, see \ref Context. Buttons that were held
 * while that changed do nothing until they have been released.
 */
class Gamepad {
	
public:
	
	enum Context {
		Menu,   // Main menu, character creation, credits: the sticks move the pointer
		Look,   // Walking around: left stick walks, right stick looks
		Cursor, // Inventory, book or note open: the sticks move the pointer
		Magic,  // Holding X: the D-pad draws runes, or the right stick together with RT
	};
	
	enum Button {
		A, B, X, Y, LB, RB, LT, RT, Back, Start, LeftStick, RightStick, Up, Down, Left, Right, ButtonCount
	};
	
	//! Read the controller. \param seconds time since the last call
	void update(float seconds, Vec2f windowSize);
	
	void setContext(Context context);
	Context context() const { return m_context; }
	
	//! The player's last input came from the controller
	bool active() const { return m_active; }
	void setInactive() { m_active = false; }
	bool connected() const { return m_connected; }
	
	bool held(Button button) const { return m_now[button] && !m_masked[button]; }
	bool pressed(Button button) const { return held(button) && !m_before[button]; }
	bool released(Button button) const { return !m_now[button] && m_before[button] && !m_wasMasked[button]; }
	
	// Game actions
	bool actionHeld(ControlAction action) const { return m_actions[action]; }
	bool actionPressed(ControlAction action) const { return m_actions[action] && !m_oldActions[action]; }
	bool actionReleased(ControlAction action) const { return !m_actions[action] && m_oldActions[action]; }
	
	//! Keys the menus understand
	bool key(int keyId) const;
	
	//! Rotation in degrees since the last frame at normal sensitivity
	Vec2f look() const { return m_look; }
	
	Vec2f pointer() const { return m_pointer; }
	void setPointer(Vec2f pos) { m_pointer = pos; }
	//! The player moved the pointer with a stick
	bool pointerMoved() const { return m_pointerMoved; }
	//! D-pad direction pressed in this frame, repeats when held
	Vec2i step() const { return m_step; }
	
	//! The rune drawn on the D-pad as numpad directions, empty if there is none. Can be fetched only once.
	std::string takeRune();
	
	//! An item is in the hand: a short press on A picked it up, the next one puts it down
	void setCarrying(bool carrying) { m_carrying = carrying; }
	//! Keep what was just picked up in the hand until A is pressed again
	void keepCarrying() { m_latched = true; }
	//! For automated tests: look at the closest object
	bool aimAssist() const { return m_aim || m_aimSmall; }
	bool aimAssistSmall() const { return m_aimSmall; }
	
private:
	
	void readButtons(float seconds);
	void readScript();
	void updateRune(float seconds, float size);
	Vec2i direction() const;
	
	Context m_context = Menu;
	bool m_active = std::getenv("ARX_GAMEPAD_ONLY") != nullptr; // Consoles have nothing else
	bool m_connected = false;
	
	std::array<bool, ButtonCount> m_now = { };
	std::array<bool, ButtonCount> m_before = { };
	std::array<bool, ButtonCount> m_masked = { };
	std::array<bool, ButtonCount> m_wasMasked = { };
	Vec2f m_leftStick = Vec2f(0.f);
	Vec2f m_rightStick = Vec2f(0.f);
	
	std::array<bool, NUM_ACTION_KEY> m_actions = { };
	std::array<bool, NUM_ACTION_KEY> m_oldActions = { };
	
	Vec2f m_look = Vec2f(0.f);
	Vec2f m_pointer = Vec2f(0.f);
	bool m_pointerMoved = false;
	Vec2i m_step = Vec2i(0);
	float m_repeat = 0.f;
	
	// Rune drawing
	Vec2i m_direction = Vec2i(0);       // Direction held on the D-pad
	float m_directionTime = 0.f;        // and for how long
	char m_lastStroke = 0;
	std::vector<Vec2i> m_strokes;       // Strokes that still have to be drawn
	float m_strokeProgress = 0.f;
	float m_strokeIdle = 0.f;
	std::string m_rune;
	std::string m_finishedRune;
	bool m_drawing = false;
	bool m_precast = false;
	
	bool m_carrying = false;
	bool m_latched = false;
	bool m_aim = false;
	bool m_aimSmall = false;
	float m_pressTime = 0.f;
	
	void * m_device = nullptr;
	float m_searchTime = 0.f;
	float m_time = 0.f;
	
	struct ScriptedPress {
		std::string name;
		float start;
		float end;
	};
	std::vector<ScriptedPress> m_script;
	bool m_scriptLoaded = false;
	
};

extern Gamepad g_gamepad;

#endif // ARX_INPUT_GAMEPAD_H
