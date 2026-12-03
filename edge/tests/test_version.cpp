#include <gtest/gtest.h>

#include "winnow/version.hpp"

TEST(Version, MatchesProjectVersion) { EXPECT_EQ(winnow::version(), "0.1.0"); }
