// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#include <QFile>
#include <QTextStream>

#include "library/autodj/smartdjnn.h"
#include "test/mixxxtest.h"

using namespace smartdj::nn;

namespace {

ConvLayer layer(int in, int out, int kernel, int dilation, Activation act, std::vector<float> w, std::vector<float> b) {
    ConvLayer l;
    l.inChannels = in;
    l.outChannels = out;
    l.kernel = kernel;
    l.dilation = dilation;
    l.activation = act;
    l.weights = std::move(w);
    l.bias = std::move(b);
    return l;
}

// A 1 in -> 1 out model with one layer.
Model single(int kernel, int dilation, Activation act, std::vector<float> w, float bias = 0.0f) {
    Model m;
    EXPECT_TRUE(m.setInput(1));
    EXPECT_TRUE(m.addLayer(layer(1, 1, kernel, dilation, act, std::move(w), {bias})));
    return m;
}

void expectNear(const std::vector<float>& a, const std::vector<float>& b, float tol = 1e-5f) {
    ASSERT_EQ(a.size(), b.size());
    for (size_t i = 0; i < a.size(); ++i) {
        EXPECT_NEAR(a[i], b[i], tol) << "index " << i;
    }
}

} // namespace

TEST(SmartDjNnTest, IdentityLayer) {
    const Model m = single(1, 1, Activation::None, {1.0f});
    const std::vector<float> x = {1, -2, 3, 0.5f};
    expectNear(m.forward(x.data(), 4), x);
}

TEST(SmartDjNnTest, MovingSumUsesZeroPadding) {
    const Model m = single(3, 1, Activation::None, {1, 1, 1});
    const std::vector<float> x = {1, 2, 3, 4};
    // edges see a zero outside the song
    expectNear(m.forward(x.data(), 4), {3, 6, 9, 7});
}

TEST(SmartDjNnTest, KernelOrderIsLeftToRight) {
    // weights [left, centre, right]
    const Model m = single(3, 1, Activation::None, {1, 10, 100});
    const std::vector<float> x = {1, 2, 3};
    // t=0: 0*1 + 1*10 + 2*100 = 210; t=1: 1 + 20 + 300 = 321; t=2: 2 + 30 + 0 = 32
    expectNear(m.forward(x.data(), 3), {210, 321, 32});
}

TEST(SmartDjNnTest, DilationSkipsBars) {
    const Model m = single(3, 2, Activation::None, {1, 1, 1});
    const std::vector<float> x = {1, 2, 3, 4, 5};
    // out[t] = x[t-2] + x[t] + x[t+2]
    expectNear(m.forward(x.data(), 5), {1 + 3, 2 + 4, 1 + 3 + 5, 2 + 4, 3 + 5});
}

TEST(SmartDjNnTest, BiasAndRelu) {
    const Model m = single(1, 1, Activation::Relu, {1.0f}, -1.0f);
    const std::vector<float> x = {0.5f, 1.0f, 3.0f};
    expectNear(m.forward(x.data(), 3), {0.0f, 0.0f, 2.0f});
}

TEST(SmartDjNnTest, SigmoidAndTanh) {
    const std::vector<float> x = {0.0f, 2.0f, -2.0f};
    expectNear(single(1, 1, Activation::Sigmoid, {1.0f}).forward(x.data(), 3),
            {0.5f, 1.0f / (1.0f + std::exp(-2.0f)), 1.0f / (1.0f + std::exp(2.0f))});
    expectNear(single(1, 1, Activation::Tanh, {1.0f}).forward(x.data(), 3),
            {0.0f, std::tanh(2.0f), std::tanh(-2.0f)});
}

TEST(SmartDjNnTest, MultipleChannels) {
    // 2 in -> 2 out, kernel 1: out0 = 2*a + b, out1 = a - b + 1
    Model m;
    ASSERT_TRUE(m.setInput(2));
    ASSERT_TRUE(m.addLayer(layer(2, 2, 1, 1, Activation::None, {2, 1, 1, -1}, {0, 1})));
    const std::vector<float> x = {1, 2, 3, 4}; // two bars: (1,2) (3,4)
    expectNear(m.forward(x.data(), 2), {4, 0, 10, 0});
}

TEST(SmartDjNnTest, LayersChain) {
    Model m;
    ASSERT_TRUE(m.setInput(1));
    ASSERT_TRUE(m.addLayer(layer(1, 1, 3, 1, Activation::None, {1, 1, 1}, {0})));
    ASSERT_TRUE(m.addLayer(layer(1, 1, 1, 1, Activation::None, {2}, {1})));
    const std::vector<float> x = {1, 2, 3, 4};
    expectNear(m.forward(x.data(), 4), {7, 13, 19, 15}); // 2 * {3,6,9,7} + 1
    EXPECT_EQ(m.outputChannels(), 1);
    EXPECT_EQ(m.layerCount(), 2u);
}

TEST(SmartDjNnTest, InputNormalisationIsApplied) {
    Model m;
    ASSERT_TRUE(m.setInput(1, {1.0f}, {2.0f}));
    ASSERT_TRUE(m.addLayer(layer(1, 1, 1, 1, Activation::None, {1.0f}, {0.0f})));
    const std::vector<float> x = {1.0f, 3.0f, 5.0f};
    expectNear(m.forward(x.data(), 3), {0.0f, 1.0f, 2.0f});
}

TEST(SmartDjNnTest, ReceptiveFieldAndParameterCount) {
    Model m;
    ASSERT_TRUE(m.setInput(4));
    ASSERT_TRUE(m.addLayer(layer(4, 8, 5, 1, Activation::Relu, std::vector<float>(8 * 4 * 5, 0.1f), std::vector<float>(8, 0.0f))));
    ASSERT_TRUE(m.addLayer(layer(8, 8, 5, 2, Activation::Relu, std::vector<float>(8 * 8 * 5, 0.1f), std::vector<float>(8, 0.0f))));
    ASSERT_TRUE(m.addLayer(layer(8, 2, 1, 1, Activation::Sigmoid, std::vector<float>(2 * 8, 0.1f), std::vector<float>(2, 0.0f))));
    // radius: 2*1 + 2*2 + 0 = 6 bars each side
    EXPECT_EQ(m.receptiveFieldRadius(), 6);
    EXPECT_EQ(m.parameterCount(), (8u * 4 * 5 + 8) + (8u * 8 * 5 + 8) + (2u * 8 + 2));
}

TEST(SmartDjNnTest, OutputOnlyDependsOnTheReceptiveField) {
    Model m;
    ASSERT_TRUE(m.setInput(1));
    ASSERT_TRUE(m.addLayer(layer(1, 1, 3, 1, Activation::Tanh, {0.5f, 1.0f, 0.5f}, {0})));
    ASSERT_TRUE(m.addLayer(layer(1, 1, 3, 2, Activation::Tanh, {0.5f, 1.0f, 0.5f}, {0})));
    ASSERT_EQ(m.receptiveFieldRadius(), 3);
    std::vector<float> a(20, 0.3f);
    std::vector<float> b = a;
    b[17] = 5.0f; // far from bar 5
    const auto ya = m.forward(a.data(), 20);
    const auto yb = m.forward(b.data(), 20);
    EXPECT_FLOAT_EQ(ya[5], yb[5]);     // unaffected
    EXPECT_NE(ya[15], yb[15]);         // within 3 bars of the change
}

TEST(SmartDjNnTest, SerializeParseRoundTrip) {
    Model m;
    ASSERT_TRUE(m.setInput(3, {0.1f, 0.2f, 0.3f}, {1.0f, 2.0f, 0.5f}));
    std::vector<float> w1(5 * 3 * 3), b1(5), w2(2 * 5), b2(2);
    for (size_t i = 0; i < w1.size(); ++i) w1[i] = std::sin(static_cast<float>(i));
    for (size_t i = 0; i < b1.size(); ++i) b1[i] = 0.1f * static_cast<float>(i);
    for (size_t i = 0; i < w2.size(); ++i) w2[i] = std::cos(static_cast<float>(i));
    b2 = {0.5f, -0.5f};
    ASSERT_TRUE(m.addLayer(layer(3, 5, 3, 2, Activation::Relu, w1, b1)));
    ASSERT_TRUE(m.addLayer(layer(5, 2, 1, 1, Activation::Sigmoid, w2, b2)));

    const auto bytes = m.serialize();
    std::string error;
    const auto parsed = Model::parse(bytes.data(), bytes.size(), &error);
    ASSERT_TRUE(parsed.has_value()) << error;
    EXPECT_EQ(parsed->inputChannels(), 3);
    EXPECT_EQ(parsed->outputChannels(), 2);
    EXPECT_EQ(parsed->parameterCount(), m.parameterCount());

    std::vector<float> x(10 * 3);
    for (size_t i = 0; i < x.size(); ++i) x[i] = std::sin(0.37f * static_cast<float>(i));
    expectNear(m.forward(x.data(), 10), parsed->forward(x.data(), 10), 0.0f);
    EXPECT_EQ(parsed->serialize(), bytes);
}

TEST(SmartDjNnTest, RejectsMalformedFiles) {
    Model m;
    ASSERT_TRUE(m.setInput(2));
    ASSERT_TRUE(m.addLayer(layer(2, 1, 1, 1, Activation::None, {1, 1}, {0})));
    const auto good = m.serialize();
    ASSERT_TRUE(Model::parse(good.data(), good.size()).has_value());

    std::string error;
    // wrong magic
    auto bad = good;
    bad[0] = 'X';
    EXPECT_FALSE(Model::parse(bad.data(), bad.size(), &error));
    EXPECT_EQ(error, "bad magic");
    // wrong version
    bad = good;
    bad[4] = 9;
    EXPECT_FALSE(Model::parse(bad.data(), bad.size(), &error));
    EXPECT_EQ(error, "unsupported version");
    // truncated at every length
    for (size_t n = 0; n < good.size(); ++n) {
        EXPECT_FALSE(Model::parse(good.data(), n).has_value()) << "length " << n;
    }
    // trailing byte
    bad = good;
    bad.push_back(0);
    EXPECT_FALSE(Model::parse(bad.data(), bad.size(), &error));
    EXPECT_EQ(error, "unexpected bytes after the last layer");
    // nothing
    EXPECT_FALSE(Model::parse(nullptr, 0).has_value());
}

TEST(SmartDjNnTest, RejectsNonFiniteAndBadShapes) {
    Model m;
    ASSERT_TRUE(m.setInput(1));
    // NaN weight
    EXPECT_FALSE(m.addLayer(layer(1, 1, 1, 1, Activation::None, {std::nanf("")}, {0})));
    // infinite bias
    EXPECT_FALSE(m.addLayer(layer(1, 1, 1, 1, Activation::None, {1}, {INFINITY})));
    // even kernel
    EXPECT_FALSE(m.addLayer(layer(1, 1, 2, 1, Activation::None, {1, 1}, {0})));
    // zero dilation, too-large kernel
    EXPECT_FALSE(m.addLayer(layer(1, 1, 3, 0, Activation::None, {1, 1, 1}, {0})));
    EXPECT_FALSE(m.addLayer(layer(1, 1, 17, 1, Activation::None, std::vector<float>(17, 1), {0})));
    // channel mismatch with the input
    EXPECT_FALSE(m.addLayer(layer(2, 1, 1, 1, Activation::None, {1, 1}, {0})));
    // wrong weight count
    EXPECT_FALSE(m.addLayer(layer(1, 1, 3, 1, Activation::None, {1, 1}, {0})));
    EXPECT_EQ(m.layerCount(), 0u);

    // invalid normalisation
    Model n;
    EXPECT_FALSE(n.setInput(2, {0, 0}, {1, 0}));       // zero std
    EXPECT_FALSE(n.setInput(2, {0}, {1, 1}));          // wrong size
    EXPECT_FALSE(n.setInput(0));
    EXPECT_FALSE(n.setInput(100000));
}

TEST(SmartDjNnTest, ChannelMismatchBetweenLayersIsRejected) {
    Model m;
    ASSERT_TRUE(m.setInput(1));
    ASSERT_TRUE(m.addLayer(layer(1, 3, 1, 1, Activation::None, {1, 1, 1}, {0, 0, 0})));
    EXPECT_FALSE(m.addLayer(layer(2, 1, 1, 1, Activation::None, {1, 1}, {0})));
}

TEST(SmartDjNnTest, InvalidModelOrInputGivesEmptyOutput) {
    Model empty;
    const float x[] = {1, 2};
    EXPECT_TRUE(empty.forward(x, 2).empty());
    const Model m = single(1, 1, Activation::None, {1.0f});
    EXPECT_TRUE(m.forward(x, 0).empty());
    EXPECT_TRUE(m.forward(nullptr, 3).empty());
    EXPECT_TRUE(m.forward(x, -1).empty());
}

TEST(SmartDjNnTest, DeterministicAcrossRuns) {
    const Model m = single(5, 3, Activation::Tanh, {0.1f, -0.2f, 0.3f, -0.4f, 0.5f}, 0.05f);
    std::vector<float> x(50);
    for (size_t i = 0; i < x.size(); ++i) x[i] = std::sin(static_cast<float>(i));
    expectNear(m.forward(x.data(), 50), m.forward(x.data(), 50), 0.0f);
}

TEST(SmartDjNnTest, PeakPicking) {
    const std::vector<float> curve = {0.1f, 0.9f, 0.2f, 0.1f, 0.6f, 0.65f, 0.3f, 0.1f, 0.8f, 0.8f, 0.1f};
    // threshold 0.5, at least 3 bars apart: peaks at 1 (0.9), 5 (0.65), 8 (0.8, first of the plateau)
    EXPECT_EQ(pickPeaks(curve, 0.5f, 3), (std::vector<int>{1, 5, 8}));
    // a higher threshold drops weaker ones
    EXPECT_EQ(pickPeaks(curve, 0.7f, 3), (std::vector<int>{1, 8}));
    // a wide minimum distance keeps only the strongest
    EXPECT_EQ(pickPeaks(curve, 0.5f, 20), (std::vector<int>{1}));
    // nothing above the threshold, or an empty curve
    EXPECT_TRUE(pickPeaks(curve, 0.95f, 3).empty());
    EXPECT_TRUE(pickPeaks({}, 0.1f, 3).empty());
    // edges can be peaks
    EXPECT_EQ(pickPeaks({0.9f, 0.1f, 0.1f, 0.8f}, 0.5f, 2), (std::vector<int>{0, 3}));
}

TEST(SmartDjNnTest, SizedLikeTheRealModelItRunsFastAndSmall) {
    // The planned MixNet-Tiny: 24 inputs -> 32 -> 32 -> 32 -> 8 outputs, 5-wide
    // kernels with dilations 1, 2, 4, over a long 400-bar song.
    Model m;
    ASSERT_TRUE(m.setInput(24));
    const auto fill = [](size_t n) {
        std::vector<float> w(n);
        for (size_t i = 0; i < n; ++i) {
            w[i] = 0.05f * std::sin(static_cast<float>(i) * 0.31f);
        }
        return w;
    };
    ASSERT_TRUE(m.addLayer(layer(24, 32, 5, 1, Activation::Relu, fill(32 * 24 * 5), std::vector<float>(32, 0.0f))));
    ASSERT_TRUE(m.addLayer(layer(32, 32, 5, 2, Activation::Relu, fill(32 * 32 * 5), std::vector<float>(32, 0.0f))));
    ASSERT_TRUE(m.addLayer(layer(32, 32, 5, 4, Activation::Relu, fill(32 * 32 * 5), std::vector<float>(32, 0.0f))));
    ASSERT_TRUE(m.addLayer(layer(32, 8, 1, 1, Activation::Sigmoid, fill(8 * 32), std::vector<float>(8, 0.0f))));

    // Small: well under the 4 MB budget (about 70 KB).
    EXPECT_LT(m.serialize().size(), 4u * 1024 * 1024);
    EXPECT_LT(m.parameterCount(), 40000u);
    EXPECT_EQ(m.receptiveFieldRadius(), 2 * 1 + 2 * 2 + 2 * 4);

    std::vector<float> x(400 * 24);
    for (size_t i = 0; i < x.size(); ++i) {
        x[i] = std::sin(static_cast<float>(i) * 0.013f);
    }
    const auto start = std::chrono::steady_clock::now();
    const auto y = m.forward(x.data(), 400);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    ASSERT_EQ(y.size(), 400u * 8u);
    for (float v : y) {
        EXPECT_GE(v, 0.0f);
        EXPECT_LE(v, 1.0f);
    }
    RecordProperty("forward_ms_400_bars", std::to_string(ms));
    std::printf("[ INFO ] MixNet-Tiny forward pass over 400 bars: %.2f ms, %zu parameters\n",
            ms, m.parameterCount());
    // Budget is 50 ms on the target PC; allow generous headroom here so the
    // test is not flaky on a busy machine.
    EXPECT_LT(ms, 250.0);
}

// A model written by the Python training tool (tools/smartdj/train_mixnet.py
// --golden) with an input and the output that independent numpy code computed.
// This proves the C++ reader and forward pass agree with the tool that writes
// the real model files.
class SmartDjNnGoldenTest : public MixxxTest {};

TEST_F(SmartDjNnGoldenTest, MatchesThePythonToolsModelFile) {
    QFile model(getTestDir().filePath(QStringLiteral("smartdj-test-data/golden.sdjm")));
    ASSERT_TRUE(model.open(QIODevice::ReadOnly)) << "missing golden.sdjm";
    const QByteArray bytes = model.readAll();
    std::string error;
    const auto parsed = Model::parse(
            reinterpret_cast<const std::uint8_t*>(bytes.constData()), bytes.size(), &error);
    ASSERT_TRUE(parsed.has_value()) << error;
    EXPECT_EQ(parsed->inputChannels(), 7);
    EXPECT_EQ(parsed->outputChannels(), 3);
    EXPECT_EQ(parsed->layerCount(), 3u);

    QFile io(getTestDir().filePath(QStringLiteral("smartdj-test-data/golden_io.txt")));
    ASSERT_TRUE(io.open(QIODevice::ReadOnly)) << "missing golden_io.txt";
    QTextStream in(&io);
    int steps = 0, inCh = 0, outCh = 0;
    in >> steps >> inCh >> outCh;
    ASSERT_EQ(inCh, parsed->inputChannels());
    ASSERT_EQ(outCh, parsed->outputChannels());
    std::vector<float> x(static_cast<size_t>(steps) * inCh);
    std::vector<float> expected(static_cast<size_t>(steps) * outCh);
    for (float& v : x) {
        in >> v;
    }
    for (float& v : expected) {
        in >> v;
    }
    ASSERT_EQ(in.status(), QTextStream::Ok);

    const std::vector<float> got = parsed->forward(x.data(), steps);
    expectNear(got, expected, 1e-4f);

    // and writing it back gives the identical file
    EXPECT_EQ(QByteArray(reinterpret_cast<const char*>(parsed->serialize().data()), bytes.size()), bytes);
}
