// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include "library/autodj/smartdjsearch.h"

using namespace smartdj;

namespace {

std::vector<SearchEntry> library() {
    return {
            {1, "Anirudh Ravichander", "Vaathi Coming"},
            {2, "Anirudh Ravichander", "Arabic Kuthu"},
            {3, "Sai Abhyankkar", "Ooroda Oththa Don"},
            {4, "Ilaiyaraaja", "Thendral Vanthu"},
            {5, "Yuvan Shankar Raja", "Thamizhan Endru Sol"},
            {6, "Devi Sri Prasad", "Koothu Dance"},
    };
}

int top(const std::vector<SearchResult>& r) {
    return r.empty() ? -1 : r.front().id;
}

bool contains(const std::vector<SearchResult>& r, int id) {
    for (const auto& x : r) {
        if (x.id == id) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(SmartDjSearchTest, FoldsTransliterationVariants) {
    EXPECT_EQ(foldForSearch("Vaathi"), foldForSearch("Vathi"));
    EXPECT_EQ(foldForSearch("Koothu"), foldForSearch("Kuthu"));
    EXPECT_EQ(foldForSearch("Kuththu"), foldForSearch("Kuthu"));
    EXPECT_EQ(foldForSearch("Thamizh"), foldForSearch("Tamil"));
    EXPECT_EQ(foldForSearch("Waathi"), foldForSearch("Vaathi"));
    EXPECT_EQ(foldForSearch("Theendral"), foldForSearch("Tindral"));
    EXPECT_EQ(foldForSearch("Dhoom"), foldForSearch("Dum"));
}

TEST(SmartDjSearchTest, FoldKeepsNonAsciiAndLowercases) {
    EXPECT_EQ(foldForSearch("ABC"), "abc");
    const std::string tamil = "\xE0\xAE\xA4\xE0\xAE\xAE\xE0\xAE\xBF\xE0\xAE\xB4\xE0\xAF\x8D"; // UTF-8 Tamil
    EXPECT_EQ(foldForSearch(tamil), tamil);
}

TEST(SmartDjSearchTest, EditDistance) {
    EXPECT_EQ(editDistance("kitten", "sitting"), 3);
    EXPECT_EQ(editDistance("", "abc"), 3);
    EXPECT_EQ(editDistance("abc", "abc"), 0);
    EXPECT_EQ(editDistance("abc", ""), 3);
}

TEST(SmartDjSearchTest, VaathiEqualsVathi) {
    EXPECT_EQ(top(searchTracks("Vathi", library())), 1);
    EXPECT_EQ(top(searchTracks("Vaathi", library())), 1);
    EXPECT_EQ(top(searchTracks("waathi coming", library())), 1);
}

TEST(SmartDjSearchTest, KoothuEqualsKuthu) {
    const auto r = searchTracks("Kuthu", library());
    EXPECT_TRUE(contains(r, 2)); // Arabic Kuthu
    EXPECT_TRUE(contains(r, 6)); // Koothu Dance
    const auto r2 = searchTracks("koothu", library());
    EXPECT_TRUE(contains(r2, 2));
    EXPECT_TRUE(contains(r2, 6));
}

TEST(SmartDjSearchTest, EveryWordMustMatch) {
    EXPECT_EQ(top(searchTracks("arabic kuthu", library())), 2);
    // "arabic" alone must not pull in Koothu Dance, and a wrong second word
    // removes the track entirely.
    EXPECT_FALSE(contains(searchTracks("arabic dance", library()), 2));
    EXPECT_TRUE(searchTracks("arabic zzzzzz", library()).empty());
}

TEST(SmartDjSearchTest, PrefixMatchesWhileTyping) {
    EXPECT_EQ(top(searchTracks("vaa", library())), 1);
    EXPECT_EQ(top(searchTracks("ooro", library())), 3);
    EXPECT_EQ(top(searchTracks("then", library())), 4);
}

TEST(SmartDjSearchTest, SmallTyposAreForgiven) {
    EXPECT_EQ(top(searchTracks("coaming", library())), 1);   // 1 typo, 6 letters
    EXPECT_EQ(top(searchTracks("aribic", library())), 2);    // 1 typo
    EXPECT_EQ(top(searchTracks("ravichandar", library())), 1); // artist, 1 typo
}

TEST(SmartDjSearchTest, ShortWordsNeedToBeExact) {
    // "don" must not match "dance" or "dan" by typo.
    const auto r = searchTracks("don", library());
    EXPECT_TRUE(contains(r, 3));
    EXPECT_FALSE(contains(r, 6));
    // Three letters, one wrong: no match.
    EXPECT_FALSE(contains(searchTracks("dun", library()), 3));
}

TEST(SmartDjSearchTest, ArtistSearchWorks) {
    const auto r = searchTracks("anirudh", library());
    EXPECT_TRUE(contains(r, 1));
    EXPECT_TRUE(contains(r, 2));
    EXPECT_EQ(r.size(), 2u);
}

TEST(SmartDjSearchTest, TitleBeatsArtistWhenBothMatch) {
    std::vector<SearchEntry> lib = {
            {1, "Raja", "Some Song"},
            {2, "Someone", "Raja"},
    };
    EXPECT_EQ(top(searchTracks("raja", lib)), 2); // title match ranks first
}

TEST(SmartDjSearchTest, TamilSpellingOfNameMatches) {
    EXPECT_EQ(top(searchTracks("tamilan", library())), 5);    // Thamizhan
    EXPECT_EQ(top(searchTracks("thamizhan", library())), 5);
    EXPECT_EQ(top(searchTracks("ilayaraja", library())), 4);  // Ilaiyaraaja: ai vs ay
}

TEST(SmartDjSearchTest, EmptyAndOddQueries) {
    EXPECT_TRUE(searchTracks("", library()).empty());
    EXPECT_TRUE(searchTracks("   ", library()).empty());
    EXPECT_TRUE(searchTracks("---", library()).empty());
    EXPECT_TRUE(searchTracks("kuthu", {}).empty());
    EXPECT_TRUE(searchTracks("kuthu", library(), 0).empty());
}

TEST(SmartDjSearchTest, LimitsResultsAndSortsBestFirst) {
    std::vector<SearchEntry> lib;
    for (int i = 0; i < 20; ++i) {
        lib.push_back({i, "A", "Kuthu " + std::to_string(i)});
    }
    const auto r = searchTracks("kuthu", lib, 5);
    EXPECT_EQ(r.size(), 5u);
    for (size_t i = 1; i < r.size(); ++i) {
        EXPECT_GE(r[i - 1].score, r[i].score);
    }
}

TEST(SmartDjSearchTest, ExactBeatsPrefixBeatsTypo) {
    std::vector<SearchEntry> lib = {
            {1, "", "Kuthuvilakku"},  // prefix
            {2, "", "Kuthu"},         // exact
            {3, "", "Kuthi"},         // typo
    };
    const auto r = searchTracks("kuthu", lib);
    ASSERT_GE(r.size(), 2u);
    EXPECT_EQ(r[0].id, 2);
    EXPECT_EQ(r[1].id, 1);
}
