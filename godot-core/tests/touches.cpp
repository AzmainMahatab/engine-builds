// g++ -std=c++17 -I godot-core/common godot-core/tests/touches.cpp -o touches && ./touches
#include "touches.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <sstream>
#include <string>

using libretro::Touch;
using libretro::Touches;

static void check(const std::string &p_seen, const std::string &p_wanted, const char *p_what) {
	if (p_seen != p_wanted) {
		std::fprintf(stderr, "not so: %s\nseen:   %s\nwanted: %s\n", p_what, p_seen.c_str(), p_wanted.c_str());
		std::exit(1);
	}
}

static Touch touch(int p_landing, float p_x, float p_y) {
	Touch touch;
	touch.landing = std::int16_t(p_landing);
	touch.x = p_x;
	touch.y = p_y;
	return touch;
}

// Ex: "down 0 at 10,20; "
static std::string follow(Touches &p_touches, std::uint64_t p_now_ms, std::initializer_list<Touch> p_there, bool p_is_muted = false) {
	Touch there[libretro::TOUCHES];
	std::size_t count = 0;
	for (const Touch &touch : p_there) {
		there[count++] = touch;
	}
	std::ostringstream seen;
	p_touches.follow(p_now_ms, there, p_is_muted, 720, [&seen](const Touches::Change &change) {
		switch (change.kind) {
			case Touches::Kind::DOWN:
				seen << (change.is_double ? "double " : "down ") << change.finger << " at " << change.x << "," << change.y << "; ";
				break;
			case Touches::Kind::DRAWN:
				seen << "drawn " << change.finger << " by " << change.way_x << "," << change.way_y << "; ";
				break;
			case Touches::Kind::UP:
				seen << "up " << change.finger << "; ";
				break;
		}
	});
	return seen.str();
}

static void each_finger_keeps_its_number_while_others_come_and_go() {
	Touches touches;
	check(follow(touches, 0, { touch(1, 10, 20) }), "down 0 at 10,20; ", "the first");
	check(follow(touches, 16, { touch(1, 10, 20), touch(2, 500, 20) }), "down 1 at 500,20; ", "one that rests says nothing");
	check(follow(touches, 32, { touch(2, 510, 25) }), "up 0; drawn 1 by 10,5; ", "the second is drawn");
	check(follow(touches, 48, { touch(2, 510, 25), touch(3, 900, 700) }), "down 0 at 900,700; ", "a free number is used again");
	check(follow(touches, 64, {}), "up 0; up 1; ", "all lifted");
}

static void a_finger_that_came_down_again_between_two_pictures_is_another() {
	Touches touches;
	follow(touches, 0, { touch(1, 10, 20) });
	check(follow(touches, 16, { touch(2, 700, 20) }), "up 0; down 0 at 700,20; ", "it was not drawn there");
}

static void two_quick_taps_near_each_other_are_a_double_one() {
	Touches touches;
	follow(touches, 0, { touch(1, 100, 100) });
	follow(touches, 50, {});
	check(follow(touches, 200, { touch(2, 130, 100) }), "double 0 at 130,100; ", "the second");
	follow(touches, 250, {});
	check(follow(touches, 300, { touch(3, 130, 100) }), "down 0 at 130,100; ", "the third is a first one");
	follow(touches, 350, {});
	check(follow(touches, 400, { touch(4, 400, 100) }), "down 0 at 400,100; ", "too far");
	follow(touches, 450, {});
	check(follow(touches, 900, { touch(5, 400, 100) }), "down 0 at 400,100; ", "too late");
}

static void a_finger_that_looks_around_is_none_of_the_game() {
	Touches touches;
	follow(touches, 0, { touch(1, 100, 100) });
	check(follow(touches, 16, { touch(1, 120, 100) }, true), "up 0; ", "it is let go when the mouse is captured");
	check(follow(touches, 32, { touch(1, 140, 100), touch(2, 300, 100) }, true), "", "nothing is told meanwhile");
	check(follow(touches, 48, { touch(1, 160, 100), touch(2, 310, 100) }), "", "nor after it, until they are lifted");
	check(touches.is_touched() ? "yes" : "no", "yes", "they are there");
	check(follow(touches, 64, {}), "", "lifted");
	check(touches.is_touched() ? "yes" : "no", "no", "none is there");
	check(follow(touches, 80, { touch(3, 300, 100) }), "down 0 at 300,100; ", "the next one counts");
}

int main() {
	each_finger_keeps_its_number_while_others_come_and_go();
	a_finger_that_came_down_again_between_two_pictures_is_another();
	two_quick_taps_near_each_other_are_a_double_one();
	a_finger_that_looks_around_is_none_of_the_game();
	std::puts("touches: all as it should be");
}
