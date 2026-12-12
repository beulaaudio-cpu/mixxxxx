// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <cmath>

#include "library/autodj/smartdjfloor.h"

using smartdj::FloorModel;
using smartdj::Genre;
using smartdj::Mood;

TEST(SmartDjFloorTest, MoodGoals) {
    EXPECT_DOUBLE_EQ(FloorModel::moodEnergy(Mood::WarmUp), 0.35);
    EXPECT_DOUBLE_EQ(FloorModel::moodEnergy(Mood::Build), 0.6);
    EXPECT_DOUBLE_EQ(FloorModel::moodEnergy(Mood::Peak), 0.9);
    EXPECT_DOUBLE_EQ(FloorModel::moodEnergy(Mood::CoolDown), 0.3);
}

TEST(SmartDjFloorTest, NudgeIsLimited) {
    FloorModel f;
    f.setMood(Mood::Build);
    f.energyUp();
    EXPECT_NEAR(f.goalEnergy(), 0.75, 1e-12);
    f.energyUp(); // no further
    EXPECT_NEAR(f.goalEnergy(), 0.75, 1e-12);
    f.energyDown();
    EXPECT_NEAR(f.goalEnergy(), 0.6, 1e-12);
    f.energyDown();
    EXPECT_NEAR(f.goalEnergy(), 0.45, 1e-12);
    f.energyDown(); // no further
    EXPECT_NEAR(f.goalEnergy(), 0.45, 1e-12);
}

TEST(SmartDjFloorTest, GoalIsClamped) {
    FloorModel f;
    f.setMood(Mood::Peak);
    f.energyUp();
    EXPECT_LE(f.goalEnergy(), 1.0);
    f.setMood(Mood::CoolDown);
    f.energyDown();
    EXPECT_GE(f.goalEnergy(), 0.0);
}

TEST(SmartDjFloorTest, ChangingMoodResetsNudge) {
    FloorModel f;
    f.energyUp();
    f.setMood(Mood::Peak);
    EXPECT_DOUBLE_EQ(f.nudge(), 0.0);
    EXPECT_DOUBLE_EQ(f.goalEnergy(), 0.9);
}

TEST(SmartDjFloorTest, CurrentEasesTowardGoal) {
    FloorModel f;
    f.setMood(Mood::WarmUp);
    f.snapToGoal();
    EXPECT_DOUBLE_EQ(f.currentEnergy(), 0.35);

    f.setMood(Mood::Peak); // goal 0.9
    // After one time constant, ~63.2% of the gap is closed.
    f.update(FloorModel::kTimeConstantSeconds);
    const double expected = 0.35 + (0.9 - 0.35) * (1.0 - std::exp(-1.0));
    EXPECT_NEAR(f.currentEnergy(), expected, 1e-9);
    EXPECT_LT(f.currentEnergy(), 0.9);

    // Long time: arrives (and never overshoots).
    for (int i = 0; i < 100; ++i) {
        f.update(10.0);
        EXPECT_LE(f.currentEnergy(), 0.9 + 1e-12);
    }
    EXPECT_NEAR(f.currentEnergy(), 0.9, 1e-6);
}

TEST(SmartDjFloorTest, UpdateIgnoresBadTime) {
    FloorModel f;
    f.setMood(Mood::Peak);
    f.snapToGoal();
    f.setMood(Mood::CoolDown);
    const double before = f.currentEnergy();
    f.update(0.0);
    f.update(-5.0);
    f.update(std::nan(""));
    EXPECT_DOUBLE_EQ(f.currentEnergy(), before);
}

TEST(SmartDjFloorTest, GenreFilter) {
    FloorModel f;
    // Empty means everything allowed.
    EXPECT_TRUE(f.genreAllowed(Genre::Kuthu));
    EXPECT_TRUE(f.genreAllowed(Genre::Melody));

    f.toggleGenre(Genre::Kuthu);
    EXPECT_TRUE(f.genreAllowed(Genre::Kuthu));
    EXPECT_FALSE(f.genreAllowed(Genre::Melody));

    f.toggleGenre(Genre::Gaana);
    EXPECT_TRUE(f.genreAllowed(Genre::Gaana));

    f.toggleGenre(Genre::Kuthu); // off again
    EXPECT_FALSE(f.genreAllowed(Genre::Kuthu));

    f.clearGenres();
    EXPECT_TRUE(f.genreAllowed(Genre::Melody));
}

TEST(SmartDjFloorTest, UnknownGenreCannotBeToggled) {
    FloorModel f;
    f.toggleGenre(Genre::Unknown);
    EXPECT_TRUE(f.allowedGenres().empty());
}
