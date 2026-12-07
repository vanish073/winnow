#include <gtest/gtest.h>

#include "winnow/replay_log.hpp"

using winnow::ReplayLog;

TEST(ReplayLog, ParsesVideoAndDetectionLines) {
  ReplayLog log;
  log.parse_line(R"({"type":"video","width":1242,"height":376,"fps":10.000,"names":["pedestrian","rider","car"]})");
  log.parse_line(R"({"type":"gop","i":0,"t":0.000,"inter_bytes":1,"activity":1.000,"speed_mps":null,"decode":true,"reason":"warmup"})");
  log.parse_line(R"({"type":"det","t":0.300,"infer_ms":50.000,"boxes":[["car",0.884,371.992,167.729,525.579,224.884],["pedestrian",0.500,1.000,2.000,3.000,4.000]],"tracks":[[1,"car",true,1,2,3,4,5,6]]})");
  log.parse_line(R"({"type":"det","t":0.400,"infer_ms":50.000,"boxes":[],"tracks":[]})");
  EXPECT_EQ(log.width, 1242);
  EXPECT_EQ(log.height, 376);
  EXPECT_DOUBLE_EQ(log.fps, 10.0);
  EXPECT_EQ(log.names, (std::vector<std::string>{"pedestrian", "rider", "car"}));
  ASSERT_EQ(log.frames.size(), 2u);
  EXPECT_DOUBLE_EQ(log.frames[0].t, 0.3);
  ASSERT_EQ(log.frames[0].dets.size(), 2u);  // track arrays are not mistaken for boxes
  EXPECT_EQ(log.frames[0].dets[0].cls, 2);
  EXPECT_FLOAT_EQ(log.frames[0].dets[0].x1, 525.579f);
  EXPECT_EQ(log.frames[0].dets[1].cls, 0);
  EXPECT_TRUE(log.frames[1].dets.empty());
}

TEST(ReplayLog, RejectsUnknownClassesAndMissingHeader) {
  ReplayLog log;
  EXPECT_THROW(log.parse_line(R"({"type":"det","t":0.1,"infer_ms":1,"boxes":[],"tracks":[]})"), std::runtime_error);
  log.parse_line(R"({"type":"video","width":10,"height":10,"fps":10,"names":["car"]})");
  EXPECT_THROW(log.parse_line(R"({"type":"det","t":0.1,"infer_ms":1,"boxes":[["tram",0.9,0,0,1,1]],"tracks":[]})"),
               std::runtime_error);
}
