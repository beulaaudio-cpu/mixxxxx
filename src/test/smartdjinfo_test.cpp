// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include "library/autodj/smartdjinfo.h"

TEST(SmartDjInfoTest, IdentityStrings) {
    EXPECT_EQ(smartdj::productName(), "DJSharky");
    EXPECT_EQ(smartdj::developerName(), "Sanjay C");
    EXPECT_FALSE(smartdj::productTagline().empty());
}

TEST(SmartDjInfoTest, MixxxAttributionIsPresent) {
    // The fork must always credit Mixxx and stay GPL.
    EXPECT_NE(smartdj::basedOnNotice().find("Mixxx"), std::string_view::npos);
    EXPECT_NE(smartdj::basedOnNotice().find("GPL"), std::string_view::npos);
    EXPECT_NE(smartdj::basedOnUrl().find("mixxxdj/mixxx"), std::string_view::npos);
}
