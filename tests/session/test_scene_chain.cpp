// SceneChain: the kept scenes in order, some bars each, asked for early, once or round and round.

#include "session/scene_chain.h"

#include <doctest/doctest.h>

#include <array>

using sinter::session::SceneChain;

TEST_CASE("scene chain: kept scenes in order, each for its bars, asked for early")
{
    const std::array<bool, 8> kept{false, true, false, true, true, false, false, false};
    SceneChain chain;
    chain.setBars(4);
    chain.setLoop(false);
    const auto first = chain.start(kept, 8.0, 4);  // 4 beats a bar: a scene lasts 16 beats
    REQUIRE(first);
    CHECK(first->scene == 1);
    CHECK(first->beat == 8.0);
    CHECK(chain.current() == 1);

    CHECK_FALSE(chain.due(kept, 10.0, 8.0));  // too early to ask
    auto step = chain.due(kept, 16.0, 8.0);   // 8 beats before 24
    REQUIRE(step);
    CHECK(step->scene == 3);
    CHECK(step->beat == 24.0);
    CHECK_FALSE(chain.due(kept, 17.0, 8.0));  // asked once only
    CHECK(chain.next(kept)->scene == 3);      // for the countdown
    CHECK(chain.current() == 1);              // not heard yet

    step = chain.due(kept, 32.0, 8.0);  // 24 heard: scene 3; scene 4 is asked for, at 40
    CHECK(chain.current() == 3);
    REQUIRE(step);
    CHECK(step->scene == 4);
    CHECK(step->beat == 40.0);

    CHECK_FALSE(chain.due(kept, 41.0, 8.0));  // scene 4 is the last one
    CHECK(chain.current() == 4);
    CHECK_FALSE(chain.next(kept));
    CHECK(chain.on());
    CHECK_FALSE(chain.due(kept, 56.0, 8.0));  // it played out
    CHECK_FALSE(chain.on());
}

TEST_CASE("scene chain: loop goes round; nothing kept: off")
{
    std::array<bool, 8> kept{};
    SceneChain chain;
    CHECK_FALSE(chain.start(kept, 0.0, 4));
    CHECK_FALSE(chain.on());

    kept[2] = kept[5] = true;
    chain.setBars(8);
    REQUIRE(chain.start(kept, 0.0, 4));
    CHECK(chain.due(kept, 24.0, 8.0)->scene == 5);
    const auto again = chain.due(kept, 56.0, 8.0);  // 5 heard from 32; then 2 again at 64
    REQUIRE(again);
    CHECK(again->scene == 2);
    CHECK(again->beat == 64.0);

    kept[5] = false;  // emptied while it plays: the chain goes on with what is kept
    CHECK(chain.next(kept)->scene == 2);
    chain.stop();
    CHECK(chain.current() == -1);
    CHECK_FALSE(chain.due(kept, 100.0, 8.0));
}
