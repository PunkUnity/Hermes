/**
 * @file tests/unit/test_hdt_feedback.cpp
 * @brief Test HDT receiver feedback v1 and bitrate advice parsing and state.
 */
#include "../tests_common.h"

#include <src/hdt_feedback.h>

#include <string>

namespace {
  void put_be(std::string &out, std::uint64_t value, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) {
      out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
  }

  std::string report(std::uint64_t ms, std::uint64_t lost, std::uint64_t datagrams = 1000, std::uint16_t rtt = 20) {
    std::string out = "HDT1";
    put_be(out, ms, 8);
    put_be(out, datagrams, 8);  // datagrams
    put_be(out, datagrams * 1200, 8);  // bytes
    put_be(out, ms / 16, 8);  // frames forwarded
    put_be(out, 7, 8);  // FEC repaired
    put_be(out, lost, 8);  // frames lost
    put_be(out, 1, 8);  // late packets
    put_be(out, rtt, 2);
    put_be(out, 3, 2);
    return out;
  }

  std::string advice(std::uint64_t ms, std::uint32_t kbps) {
    std::string out = "HDA1";
    put_be(out, ms, 8);
    put_be(out, kbps, 4);
    return out;
  }
}  // namespace

TEST(HdtFeedback, ParsesTheExactReportLayout) {
  const auto parsed = hdt::parse_report(report(12000, 24, 5000, 31));
  ASSERT_TRUE(parsed);
  EXPECT_EQ(parsed->client_ms, 12000u);
  EXPECT_EQ(parsed->datagrams, 5000u);
  EXPECT_EQ(parsed->bytes, 5000u * 1200u);
  EXPECT_EQ(parsed->frames_forwarded, 750u);
  EXPECT_EQ(parsed->fec_repaired, 7u);
  EXPECT_EQ(parsed->frames_lost, 24u);
  EXPECT_EQ(parsed->late_packets, 1u);
  EXPECT_EQ(parsed->rtt_ms, 31u);
  EXPECT_EQ(parsed->rtt_var_ms, 3u);
}

TEST(HdtFeedback, RefusesWrongSizeOrMagic) {
  auto good = report(1000, 0);
  EXPECT_FALSE(hdt::parse_report(good.substr(0, 63)));
  EXPECT_FALSE(hdt::parse_report(good + "x"));
  good[3] = '2';
  EXPECT_FALSE(hdt::parse_report(good));
  EXPECT_FALSE(hdt::parse_report(advice(1000, 5000)));
}

TEST(HdtFeedback, ParsesAdvice) {
  const auto parsed = hdt::parse_advice(advice(4200, 18000));
  ASSERT_TRUE(parsed);
  EXPECT_EQ(parsed->client_ms, 4200u);
  EXPECT_EQ(parsed->kbps, 18000u);
  EXPECT_FALSE(hdt::parse_advice(advice(4200, 18000).substr(0, 15)));
  EXPECT_FALSE(hdt::parse_advice(report(4200, 0)));
}

TEST(HdtFeedback, FollowsTheReceiverContract) {
  hdt::receiver_t receiver;

  // The first report is the baseline.
  EXPECT_EQ(receiver.accept(*hdt::parse_report(report(10000, 20))).verdict, hdt::receiver_t::verdict_e::baseline);

  // A missed report costs one interval: 12,000 ms / 24 lost after 10,000 ms / 20.
  auto result = receiver.accept(*hdt::parse_report(report(12000, 24)));
  EXPECT_EQ(result.verdict, hdt::receiver_t::verdict_e::accepted);
  ASSERT_TRUE(result.interval);
  EXPECT_EQ(result.interval->ms, 2000u);
  EXPECT_EQ(result.interval->frames_lost, 4u);

  // A delayed 11,000 ms report is stale, and so is a duplicate.
  EXPECT_EQ(receiver.accept(*hdt::parse_report(report(11000, 22))).verdict, hdt::receiver_t::verdict_e::stale);
  EXPECT_EQ(receiver.accept(*hdt::parse_report(report(12000, 24))).verdict, hdt::receiver_t::verdict_e::stale);

  // Counters that go backwards are refused, and the baseline stays where it was.
  EXPECT_EQ(receiver.accept(*hdt::parse_report(report(13000, 10))).verdict, hdt::receiver_t::verdict_e::regressed);
  result = receiver.accept(*hdt::parse_report(report(14000, 30)));
  EXPECT_EQ(result.verdict, hdt::receiver_t::verdict_e::accepted);
  EXPECT_EQ(result.interval->ms, 2000u);
  EXPECT_EQ(result.interval->frames_lost, 6u);
}

TEST(HdtFeedback, KeepsOnlyNewerAdvice) {
  hdt::receiver_t receiver;
  EXPECT_TRUE(receiver.accept(*hdt::parse_advice(advice(2000, 20000))));
  EXPECT_FALSE(receiver.accept(*hdt::parse_advice(advice(2000, 16000))));
  EXPECT_FALSE(receiver.accept(*hdt::parse_advice(advice(1000, 16000))));
  EXPECT_TRUE(receiver.accept(*hdt::parse_advice(advice(3000, 16000))));
  EXPECT_EQ(receiver.last_advice()->kbps, 16000u);
}
