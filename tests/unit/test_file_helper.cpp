#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include <utils/file_helper.h>

using namespace zr::utils;

namespace {

class FileHelperTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string dir = ZR_TEST_ASSET_DIR;
        if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') {
            dir += '/';
        }
        FileHelper::set_assert_base_dir(dir);
    }
};

}  // namespace

TEST_F(FileHelperTest, LoadsTextContent) {
    FileHelper helper;
    const std::string content = helper.load_content("fixtures/text/hello.txt");
    EXPECT_EQ(content.rfind("hello", 0), 0u);
    EXPECT_NE(content.find("world"), std::string::npos);
}

TEST_F(FileHelperTest, SplitsLines) {
    FileHelper helper;
    const auto lines = helper.get_lines_from_file("fixtures/text/hello.txt");
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], "hello");
    EXPECT_EQ(lines[1], "world");
}

TEST_F(FileHelperTest, ExtractsDirectoryName) {
    FileHelper helper;
    EXPECT_EQ(helper.get_dir_name_from_path("a/b/c.txt"), "a/b/");
    EXPECT_EQ(helper.get_dir_name_from_path("a\\b\\c.txt"), "a\\b\\");
    EXPECT_EQ(helper.get_dir_name_from_path("c.txt"), "");
}

TEST_F(FileHelperTest, ListsFilesInDirectory) {
    const auto files = FileHelper::list_files("fixtures/text");
    EXPECT_NE(std::find(files.begin(), files.end(), "hello.txt"), files.end());
}

TEST_F(FileHelperTest, DetectsDirectories) {
    EXPECT_TRUE(FileHelper::is_directory("fixtures"));
    EXPECT_FALSE(FileHelper::is_directory("fixtures/does_not_exist"));
}