// Aseprite Document Library
// Copyright (c) 2026 Igara Studio S.A.
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include <gtest/gtest.h>

#include "base/fs.h"
#include "doc/cel.h"
#include "doc/document.h"
#include "doc/image.h"
#include "doc/layer_smart_object.h"
#include "doc/primitives.h"
#include "doc/sprite.h"
#include "doc/tag.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>

using namespace doc;

namespace {

ImageRef makePatternImage(int w, int h, color_t c1, color_t c2)
{
  ImageRef img(Image::create(IMAGE_RGB, w, h));
  clear_image(img.get(), 0);
  fill_rect(img.get(), 0, 0, w / 2, h - 1, c1);
  fill_rect(img.get(), w / 2, 0, w - 1, h - 1, c2);
  return img;
}

int countOpaquePixels(const Image* img)
{
  int count = 0;
  for (int y = 0; y < img->height(); ++y) {
    const uint32_t* __restrict row =
      reinterpret_cast<const uint32_t*>(img->getPixelAddress(0, y));
    for (int x = 0; x < img->width(); ++x) {
      if (rgba_geta(row[x]) > 0)
        ++count;
    }
  }
  return count;
}

} // namespace

TEST(LayerSmartObject, RenderTransformedImageFastModeVsQuality)
{
  auto hostDoc = std::make_unique<Document>();
  Sprite* spr = new Sprite(ImageSpec(ColorMode::RGB, 32, 32), 256);
  hostDoc->sprites().add(spr);
  auto* smart = new LayerSmartObject(spr, "");
  spr->root()->addLayer(smart);
  smart->setSourceSize(gfx::Size(8, 6));

  ImageRef src = makePatternImage(8, 6, rgba(255, 0, 0, 255), rgba(0, 128, 255, 255));

  ImageRef dstSlow, dstFast;
  gfx::Point posSlow, posFast;
  EXPECT_FALSE(smart->renderTransformedImage(
    nullptr, dstSlow, posSlow, LayerSmartObject::FrameTransform{}, false));

  LayerSmartObject::FrameTransform tr{ gfx::PointF(5.0, 4.0),
                                       gfx::PointF(1.5, 1.25),
                                       33.0,
                                       false,
                                       false };
  EXPECT_TRUE(smart->renderTransformedImage(src.get(), dstSlow, posSlow, tr, false));
  EXPECT_TRUE(smart->renderTransformedImage(src.get(), dstFast, posFast, tr, true));
  ASSERT_TRUE(dstSlow);
  ASSERT_TRUE(dstFast);
  EXPECT_EQ(posSlow, posFast);
  EXPECT_EQ(dstSlow->size(), dstFast->size());
  EXPECT_GT(countOpaquePixels(dstSlow.get()), 0);
  EXPECT_GT(countOpaquePixels(dstFast.get()), 0);
}

TEST(LayerSmartObject, CalcTransformedCelPositionMatchesAllBranches)
{
  auto hostDoc = std::make_unique<Document>();
  Sprite* spr = new Sprite(ImageSpec(ColorMode::RGB, 64, 64), 256);
  hostDoc->sprites().add(spr);
  auto* smart = new LayerSmartObject(spr, "");
  spr->root()->addLayer(smart);
  smart->setPivot(gfx::PointF(0.25, 0.75));

  const int srcW = 8;
  const int srcH = 6;
  ImageRef src = makePatternImage(srcW, srcH, rgba(255, 0, 0, 255), rgba(0, 255, 0, 255));

  // Empty source guard
  EXPECT_EQ(gfx::Point(3, -2),
            smart->calcTransformedCelPosition(
              0, 0, { gfx::PointF(3.8, -1.2), gfx::PointF(2.0, 2.0), 45.0, false, false }));

  const LayerSmartObject::FrameTransform cases[] = {
    // Identity
    { gfx::PointF(2.7, -1.2), gfx::PointF(1.0, 1.0), 0.0, false, false },
    // Flips only
    { gfx::PointF(4.1, 7.9), gfx::PointF(1.0, 1.0), 0.0, true, true },
    // Scale only (must NOT add calcCornerBounds offset)
    { gfx::PointF(10.6, 5.2), gfx::PointF(2.5, 0.5), 0.0, false, false },
    // Negative scale only (flips + scale, angle = 0)
    { gfx::PointF(3.0, 4.0), gfx::PointF(-2.0, 1.5), 360.0, false, true },
    // Right-angle multiples with unit and non-unit scale
    { gfx::PointF(12.0, 10.0), gfx::PointF(1.0, 1.0), 90.0, false, false },
    { gfx::PointF(12.0, 10.0), gfx::PointF(2.0, 1.5), 180.0, false, false },
    { gfx::PointF(12.0, 10.0), gfx::PointF(1.5, 2.0), 270.0, true, false },
    { gfx::PointF(12.0, 10.0), gfx::PointF(1.2, 0.8), -90.0, false, false },
    // Arbitrary angles
    { gfx::PointF(8.3, 9.7), gfx::PointF(1.0, 1.0), 37.5, false, false },
    { gfx::PointF(8.3, 9.7), gfx::PointF(2.25, 1.5), -45.0, true, false },
    { gfx::PointF(-4.0, 6.0), gfx::PointF(0.75, 1.8), 123.0, false, true },
  };

  for (const auto& tr : cases) {
    ImageRef dst;
    gfx::Point renderedPos;
    ASSERT_TRUE(smart->renderTransformedImage(src.get(), dst, renderedPos, tr, false));
    EXPECT_EQ(renderedPos, smart->calcTransformedCelPosition(srcW, srcH, tr))
      << "angle=" << tr.angle << " scale=(" << tr.scale.x << "," << tr.scale.y << ")";
    EXPECT_EQ(gfx::Rect(renderedPos, dst->size()), smart->calcTransformedCelBounds(srcW, srcH, tr))
      << "angle=" << tr.angle << " scale=(" << tr.scale.x << "," << tr.scale.y << ")";
  }
}

TEST(LayerSmartObject, SetUserDataFrameDiffing)
{
  auto srcDoc = std::make_unique<Document>();
  Sprite* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
  srcSpr->setTotalFrames(frame_t(2));
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);

  ImageRef srcImg0(Image::create(IMAGE_RGB, 4, 4));
  clear_image(srcImg0.get(), rgba(255, 0, 0, 255));
  srcLayer->addCel(new Cel(frame_t(0), srcImg0));

  ImageRef srcImg1(Image::create(IMAGE_RGB, 4, 4));
  clear_image(srcImg1.get(), rgba(0, 255, 0, 255));
  srcLayer->addCel(new Cel(frame_t(1), srcImg1));

  Tag* tagIdle = new Tag(frame_t(0), frame_t(0));
  tagIdle->setName("Idle");
  srcSpr->tags().add(tagIdle);
  Tag* tagRun = new Tag(frame_t(1), frame_t(1));
  tagRun->setName("Run");
  srcSpr->tags().add(tagRun);

  auto hostDoc = std::make_unique<Document>();
  Sprite* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
  hostSpr->setTotalFrames(frame_t(3));
  hostDoc->sprites().add(hostSpr);
  auto* smart = new LayerSmartObject(hostSpr, "");
  hostSpr->root()->addLayer(smart);
  smart->setLinkedDoc(srcDoc.get());
  smart->setSourceSize(gfx::Size(4, 4));
  smart->syncPropertiesToUserData();
  smart->renderAllCels();

  ASSERT_EQ(3, smart->cels().size());
  const ObjectId origImg0 = smart->cel(frame_t(0))->image()->id();
  const ObjectId origImg1 = smart->cel(frame_t(1))->image()->id();
  const ObjectId origImg2 = smart->cel(frame_t(2))->image()->id();

  // 1. Adding transform for frame 1 re-renders ONLY frame 1
  UserData ud = smart->userData();
  LayerSmartObject::FrameTransform f1Tr{ gfx::PointF(5.0, 6.0),
                                         gfx::PointF(2.0, 2.0),
                                         0.0,
                                         false,
                                         false };
  smart->writeFrameTransform(ud, frame_t(1), f1Tr);
  smart->setUserData(ud);

  EXPECT_EQ(origImg0, smart->cel(frame_t(0))->image()->id());
  EXPECT_NE(origImg1, smart->cel(frame_t(1))->image()->id());
  EXPECT_EQ(origImg2, smart->cel(frame_t(2))->image()->id());
  EXPECT_EQ(gfx::Point(5, 6), smart->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Size(8, 8), smart->cel(frame_t(1))->image()->size());

  // 2. Modifying frame 1 transform re-renders ONLY frame 1
  const ObjectId modImg1 = smart->cel(frame_t(1))->image()->id();
  f1Tr.position = gfx::PointF(2.0, 3.0);
  smart->writeFrameTransform(ud, frame_t(1), f1Tr);
  smart->setUserData(ud);

  EXPECT_EQ(origImg0, smart->cel(frame_t(0))->image()->id());
  EXPECT_NE(modImg1, smart->cel(frame_t(1))->image()->id());
  EXPECT_EQ(origImg2, smart->cel(frame_t(2))->image()->id());
  EXPECT_EQ(gfx::Point(2, 3), smart->cel(frame_t(1))->position());

  // 3. Removing frame 1 transform re-renders ONLY frame 1 back to default size
  const ObjectId beforeRemoveImg1 = smart->cel(frame_t(1))->image()->id();
  ud.properties("smart_object_frame_transforms").erase("1");
  smart->setUserData(ud);

  EXPECT_EQ(origImg0, smart->cel(frame_t(0))->image()->id());
  EXPECT_NE(beforeRemoveImg1, smart->cel(frame_t(1))->image()->id());
  EXPECT_EQ(origImg2, smart->cel(frame_t(2))->image()->id());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Size(4, 4), smart->cel(frame_t(1))->image()->size());

  // 4. Malformed frame transform keys are safely ignored without crashing
  const ObjectId stableImg0 = smart->cel(frame_t(0))->image()->id();
  const ObjectId stableImg1 = smart->cel(frame_t(1))->image()->id();
  ud.properties("smart_object_frame_transforms")["not_a_number"] = std::string("bad");
  ud.properties("smart_object_frame_transforms")["999"] = std::string("out_of_range");
  smart->setUserData(ud);
  EXPECT_TRUE(LayerSmartObject::frameTransforms(smart->userData()).empty());
  EXPECT_EQ(stableImg0, smart->cel(frame_t(0))->image()->id());
  EXPECT_EQ(stableImg1, smart->cel(frame_t(1))->image()->id());

  // 5. Changing animation_states re-renders all frames
  ud.properties("smart_object")["animation_states"] = std::string("1=Idle;2=Run");
  smart->setUserData(ud);
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(smart->cel(frame_t(0))->image(), 0, 0));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(smart->cel(frame_t(1))->image(), 0, 0));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(smart->cel(frame_t(2))->image(), 0, 0));
}

TEST(LayerSmartObject, BatchFrameTransformWritePreservesUnselectedLinkedFrames)
{
  auto srcDoc = std::make_unique<Document>();
  Sprite* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);

  ImageRef srcImg(Image::create(IMAGE_RGB, 4, 4));
  clear_image(srcImg.get(), rgba(255, 0, 0, 255));
  srcLayer->addCel(new Cel(frame_t(0), srcImg));

  auto hostDoc = std::make_unique<Document>();
  Sprite* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 24, 24), 256);
  hostSpr->setTotalFrames(frame_t(4));
  hostDoc->sprites().add(hostSpr);

  auto* smart = new LayerSmartObject(hostSpr, "");
  hostSpr->root()->addLayer(smart);
  smart->setLinkedDoc(srcDoc.get());
  smart->setSourceSize(gfx::Size(4, 4));
  smart->syncPropertiesToUserData();
  smart->renderAllCels();

  ASSERT_EQ(4, smart->cels().size());
  const ObjectId sharedDataId = smart->cel(frame_t(0))->data()->id();
  EXPECT_EQ(sharedDataId, smart->cel(frame_t(1))->data()->id());
  EXPECT_EQ(sharedDataId, smart->cel(frame_t(2))->data()->id());
  EXPECT_EQ(sharedDataId, smart->cel(frame_t(3))->data()->id());
  EXPECT_EQ(4, smart->cel(frame_t(0))->data()->refs());

  const UserData origUd = smart->userData();
  UserData ud = origUd;
  for (frame_t f : { frame_t(1), frame_t(2) }) {
    auto tr = smart->transformForFrame(f);
    tr.position += gfx::PointF(6.0, 4.0);
    tr.angle += 90.0;
    smart->writeFrameTransform(ud, f, tr);
  }
  smart->setUserData(ud);

  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(0))->position());
  EXPECT_EQ(gfx::Point(6, 4), smart->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Point(6, 4), smart->cel(frame_t(2))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(3))->position());
  EXPECT_EQ(sharedDataId, smart->cel(frame_t(0))->data()->id());
  EXPECT_EQ(sharedDataId, smart->cel(frame_t(3))->data()->id());
  EXPECT_NE(sharedDataId, smart->cel(frame_t(1))->data()->id());
  EXPECT_NE(sharedDataId, smart->cel(frame_t(2))->data()->id());
  EXPECT_EQ(2, smart->cel(frame_t(0))->data()->refs());

  // Simulated Undo via UserData restore
  smart->setUserData(origUd);
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(2))->position());
  EXPECT_TRUE(LayerSmartObject::frameTransforms(smart->userData()).empty());
}

TEST(LayerSmartObject, SetUserDataDoesNotResurrectCutCels)
{
  auto srcDoc = std::make_unique<Document>();
  Sprite* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 6), 256);
  srcSpr->setTotalFrames(frame_t(2));
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);

  ImageRef srcImg0(Image::create(IMAGE_RGB, 4, 6));
  clear_image(srcImg0.get(), rgba(255, 0, 0, 255));
  srcLayer->addCel(new Cel(frame_t(0), srcImg0));

  ImageRef srcImg1(Image::create(IMAGE_RGB, 4, 6));
  clear_image(srcImg1.get(), rgba(0, 255, 0, 255));
  srcLayer->addCel(new Cel(frame_t(1), srcImg1));

  Tag* tagIdle = new Tag(frame_t(0), frame_t(0));
  tagIdle->setName("Idle");
  srcSpr->tags().add(tagIdle);
  Tag* tagRun = new Tag(frame_t(1), frame_t(1));
  tagRun->setName("Run");
  srcSpr->tags().add(tagRun);

  auto hostDoc = std::make_unique<Document>();
  Sprite* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 24, 24), 256);
  hostSpr->setTotalFrames(frame_t(3));
  hostDoc->sprites().add(hostSpr);

  auto* smart = new LayerSmartObject(hostSpr, "");
  hostSpr->root()->addLayer(smart);
  smart->setLinkedDoc(srcDoc.get());
  smart->setSourceSize(gfx::Size(4, 6));
  smart->syncPropertiesToUserData();
  smart->renderAllCels();
  ASSERT_EQ(3, smart->cels().size());

  // Simulate Timeline Cut on frame 0
  Cel* cutCel0 = smart->cel(frame_t(0));
  ASSERT_NE(nullptr, cutCel0);
  smart->removeCel(cutCel0);
  delete cutCel0;
  ASSERT_EQ(nullptr, smart->cel(frame_t(0)));

  // 1. Per-frame transform change (!layerPropsChanged) must NOT resurrect frame 0
  UserData ud = smart->userData();
  LayerSmartObject::FrameTransform tr1{ gfx::PointF(2.0, 3.0),
                                         gfx::PointF(1.0, 1.0),
                                         90.0,
                                         false,
                                         false };
  smart->writeFrameTransform(ud, frame_t(1), tr1);
  smart->setUserData(ud);
  EXPECT_EQ(nullptr, smart->cel(frame_t(0)));
  ASSERT_NE(nullptr, smart->cel(frame_t(1)));
  EXPECT_EQ(gfx::Size(6, 4), smart->cel(frame_t(1))->image()->size());

  // 2. Global transform change (layerPropsChanged) must NOT resurrect frame 0
  ud.properties("smart_object")["angle"] = 90.0;
  smart->setUserData(ud);
  EXPECT_EQ(nullptr, smart->cel(frame_t(0)));
  ASSERT_NE(nullptr, smart->cel(frame_t(2)));
  EXPECT_EQ(gfx::Size(6, 4), smart->cel(frame_t(2))->image()->size());

  // 3. Animation states change (layerPropsChanged) must NOT resurrect frame 0
  ud.properties("smart_object")["animation_states"] = std::string("1=Idle;2=Run");
  smart->setUserData(ud);
  EXPECT_EQ(nullptr, smart->cel(frame_t(0)));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(smart->cel(frame_t(2))->image(), 0, 0));

  // 3b. Timeline mapping Fixed -> Loop via setUserData updates existing linked cels without
  // resurrecting cut frame 0
  {
    UserData udFixed = smart->userData();
    udFixed.properties("smart_object")["timeline_mapping"] = std::string("Fixed");
    udFixed.properties("smart_object")["animation_states"] = std::string("");
    udFixed.properties("smart_object_frame_transforms").clear();
    smart->setUserData(udFixed);
    ASSERT_EQ(nullptr, smart->cel(frame_t(0)));
    // Re-link frame 2 to frame 1 to match Fixed-mode linked state
    Cel* c2 = smart->cel(frame_t(2));
    ASSERT_NE(nullptr, c2);
    c2->setDataRef(smart->cel(frame_t(1))->dataRef());
    EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(smart->cel(frame_t(1))->image(), 0, 0));
    EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(smart->cel(frame_t(2))->image(), 0, 0));

    UserData udLoop = smart->userData();
    udLoop.properties("smart_object")["timeline_mapping"] = std::string("Loop");
    smart->setUserData(udLoop);
    EXPECT_EQ(nullptr, smart->cel(frame_t(0)));
    EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(smart->cel(frame_t(1))->image(), 0, 0));
    EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(smart->cel(frame_t(2))->image(), 0, 0));
  }

  // 4. Cutting all remaining cels leaves cels() empty without resurrection on setUserData
  for (frame_t f : { frame_t(1), frame_t(2) }) {
    Cel* c = smart->cel(f);
    ASSERT_NE(nullptr, c);
    smart->removeCel(c);
    delete c;
  }
  EXPECT_TRUE(smart->cels().empty());
  ud.properties("smart_object")["angle"] = 180.0;
  smart->setUserData(ud);
  EXPECT_TRUE(smart->cels().empty());
}

TEST(LayerSmartObject, NearZeroAngleAndZeroScaleNoPositionJumpOrCrash)
{
  auto hostDoc = std::make_unique<Document>();
  Sprite* spr = new Sprite(ImageSpec(ColorMode::RGB, 64, 64), 256);
  hostDoc->sprites().add(spr);
  auto* smart = new LayerSmartObject(spr, "");
  spr->root()->addLayer(smart);
  smart->setPivot(gfx::PointF(0.5, 0.5));

  ImageRef src = makePatternImage(16, 16, rgba(255, 0, 0, 255), rgba(0, 255, 0, 255));

  // T5-G2: angle = 0, 0.0005, 359.9995, -0.0005 with scale != (1,1) must not jump by 9 px
  const LayerSmartObject::FrameTransform zeroRef{
    gfx::PointF(20.0, 20.0), gfx::PointF(2.0, 2.0), 0.0, false, false
  };
  ImageRef refImg;
  gfx::Point refPos;
  ASSERT_TRUE(smart->renderTransformedImage(src.get(), refImg, refPos, zeroRef, false));
  EXPECT_EQ(gfx::Point(20, 20), refPos);
  EXPECT_EQ(gfx::Size(32, 32), refImg->size());
  EXPECT_EQ(refPos, smart->calcTransformedCelPosition(16, 16, zeroRef));
  EXPECT_EQ(gfx::Rect(20, 20, 32, 32), smart->calcTransformedCelBounds(16, 16, zeroRef));

  for (double angle : { 0.0005, 359.9995, -0.0005, 360.0 }) {
    const LayerSmartObject::FrameTransform tr{
      gfx::PointF(20.0, 20.0), gfx::PointF(2.0, 2.0), angle, false, false
    };
    ImageRef dst;
    gfx::Point pos;
    ASSERT_TRUE(smart->renderTransformedImage(src.get(), dst, pos, tr, false));
    EXPECT_EQ(gfx::Point(20, 20), pos) << "angle=" << angle;
    EXPECT_EQ(gfx::Size(32, 32), dst->size()) << "angle=" << angle;
    EXPECT_EQ(pos, smart->calcTransformedCelPosition(16, 16, tr)) << "angle=" << angle;
    EXPECT_EQ(gfx::Rect(20, 20, 32, 32), smart->calcTransformedCelBounds(16, 16, tr))
      << "angle=" << angle;
  }

  // Zero scale with 45 deg angle must produce valid 1x1 / 12x12 image without crash
  for (const gfx::PointF& sc : { gfx::PointF(0.0, 0.0), gfx::PointF(0.0, 1.0) }) {
    const LayerSmartObject::FrameTransform tr{
      gfx::PointF(10.0, 10.0), sc, 45.0, false, false
    };
    ImageRef dst;
    gfx::Point pos;
    EXPECT_TRUE(smart->renderTransformedImage(src.get(), dst, pos, tr, false));
    ASSERT_NE(nullptr, dst);
    EXPECT_GE(dst->width(), 1);
    EXPECT_GE(dst->height(), 1);
    EXPECT_EQ(pos, smart->calcTransformedCelPosition(16, 16, tr));
    EXPECT_EQ(gfx::Rect(pos, dst->size()), smart->calcTransformedCelBounds(16, 16, tr));
  }
}

TEST(LayerSmartObject, SetTimelineMappingAndTransformsDoNotResurrectClearedCels)
{
  auto srcDoc = std::make_unique<Document>();
  Sprite* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
  srcSpr->setTotalFrames(frame_t(2));
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);

  ImageRef srcImg0(Image::create(IMAGE_RGB, 4, 4));
  clear_image(srcImg0.get(), rgba(255, 0, 0, 255));
  srcLayer->addCel(new Cel(frame_t(0), srcImg0));
  ImageRef srcImg1(Image::create(IMAGE_RGB, 4, 4));
  clear_image(srcImg1.get(), rgba(0, 255, 0, 255));
  srcLayer->addCel(new Cel(frame_t(1), srcImg1));

  auto hostDoc = std::make_unique<Document>();
  Sprite* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
  hostSpr->setTotalFrames(frame_t(4));
  hostDoc->sprites().add(hostSpr);

  auto* smart = new LayerSmartObject(hostSpr, "");
  hostSpr->root()->addLayer(smart);
  smart->setLinkedDoc(srcDoc.get());
  smart->setSourceSize(gfx::Size(4, 4));
  smart->syncPropertiesToUserData();
  smart->syncFrames(hostSpr->totalFrames());
  ASSERT_EQ(4, smart->cels().size());

  // T5-G3: Clear frame 0 and switch timelineMapping -> frame 0 must NOT resurrect
  Cel* c0 = smart->cel(frame_t(0));
  ASSERT_NE(nullptr, c0);
  smart->removeCel(c0);
  delete c0;
  ASSERT_EQ(nullptr, smart->cel(frame_t(0)));
  ASSERT_EQ(3, smart->cels().size());

  smart->setTimelineMapping(TimelineMapping::Fixed);
  EXPECT_EQ(nullptr, smart->cel(frame_t(0)));
  EXPECT_EQ(3, smart->cels().size());
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(smart->cel(frame_t(1))->image(), 0, 0));

  smart->setTimelineMapping(TimelineMapping::Loop);
  EXPECT_EQ(nullptr, smart->cel(frame_t(0)));
  EXPECT_EQ(3, smart->cels().size());
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(smart->cel(frame_t(1))->image(), 0, 0));

  // Clear all remaining cels, then call setTransform / resetTransform / setTimelineMapping /
  // renderAllCels -> zero cels may resurrect
  for (frame_t f : { frame_t(1), frame_t(2), frame_t(3) }) {
    Cel* c = smart->cel(f);
    ASSERT_NE(nullptr, c);
    smart->removeCel(c);
    delete c;
  }
  ASSERT_TRUE(smart->cels().empty());

  smart->setTransform(gfx::PointF(2.0, 2.0), gfx::PointF(2.0, 2.0), 90.0, true, false);
  EXPECT_TRUE(smart->cels().empty());
  smart->resetTransform();
  EXPECT_TRUE(smart->cels().empty());
  smart->setTimelineMapping(TimelineMapping::Hold);
  EXPECT_TRUE(smart->cels().empty());
  smart->renderAllCels();
  EXPECT_TRUE(smart->cels().empty());
}

TEST(LayerSmartObject, MissingSourcePureTranslationUpdatesCelPositionAndDetachesLinks)
{
  // T5-G1: Build cels while source doc is attached, then detach/clear source doc
  auto srcDoc = std::make_unique<Document>();
  Sprite* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 8, 8), 256);
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);
  ImageRef srcImg(Image::create(IMAGE_RGB, 8, 8));
  clear_image(srcImg.get(), rgba(255, 0, 0, 255));
  srcLayer->addCel(new Cel(frame_t(0), srcImg));

  auto hostDoc = std::make_unique<Document>();
  Sprite* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 48, 48), 256);
  hostSpr->setTotalFrames(frame_t(3));
  hostDoc->sprites().add(hostSpr);

  auto* smart = new LayerSmartObject(hostSpr, "");
  hostSpr->root()->addLayer(smart);
  smart->setLinkedDoc(srcDoc.get());
  smart->setSourceSize(gfx::Size(8, 8));
  smart->setTransform(gfx::PointF(8.0, 8.0), gfx::PointF(1.5, 1.5), 45.0, true, false);
  smart->syncFrames(hostSpr->totalFrames());

  ASSERT_EQ(3, smart->cels().size());
  const gfx::Point initPos = smart->cel(frame_t(0))->position();
  const gfx::Size initSize = smart->cel(frame_t(0))->image()->size();
  ASSERT_EQ(3, smart->cel(frame_t(0))->data()->refs());

  // Switch filepath to a nonexistent file on disk so compositeSourceFrame returns nullptr
  smart->setFilepath("/nonexistent/missing_source_t5_g1.aseprite");
  ASSERT_EQ(nullptr, smart->compositeSourceFrame(frame_t(0)));

  // 1. Per-frame pure translation on frame 1 updates cel(1) position without moving frames 0 or 2
  {
    UserData ud = smart->userData();
    auto tr1 = smart->transformForFrame(frame_t(1));
    tr1.position += gfx::PointF(7.0, 5.0);
    smart->writeFrameTransform(ud, frame_t(1), tr1);
    smart->setUserData(ud);

    EXPECT_EQ(initPos, smart->cel(frame_t(0))->position());
    EXPECT_EQ(initPos + gfx::Point(7, 5), smart->cel(frame_t(1))->position());
    EXPECT_EQ(initPos, smart->cel(frame_t(2))->position());
    EXPECT_EQ(initSize, smart->cel(frame_t(1))->image()->size());
  }

  // 2. Global pure translation (all frames) updates all cels without double-shifting linked cels
  {
    UserData ud = smart->userData();
    ud.properties("smart_object")["pos_x"] = 12.0;
    ud.properties("smart_object")["pos_y"] = 11.0;
    auto tr1 = smart->transformForFrame(frame_t(1));
    tr1.position += gfx::PointF(4.0, 3.0);
    smart->writeFrameTransform(ud, frame_t(1), tr1);
    smart->setUserData(ud);

    EXPECT_EQ(initPos + gfx::Point(4, 3), smart->cel(frame_t(0))->position());
    EXPECT_EQ(initPos + gfx::Point(11, 8), smart->cel(frame_t(1))->position());
    EXPECT_EQ(initPos + gfx::Point(4, 3), smart->cel(frame_t(2))->position());
  }
}

TEST(LayerSmartObject, UsesTheOwnedSourceAfterCacheReplacement)
{
  const auto path = base::join_path(base::get_temp_path(), "ase_lso_source_cache_test.tmp");
  struct Cleanup {
    std::string path;
    ~Cleanup()
    {
      LayerSmartObject::setDetachedDoc(path, nullptr);
      std::remove(path.c_str());
    }
  } cleanup{ path };
  {
    std::ofstream source(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(source.is_open());
    source << "stub";
  }
  const auto timestamp = LayerSmartObject::fileModificationEpoch(path);
  ASSERT_GT(timestamp, 1u);

  Document host;
  auto* sprite = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
  host.sprites().add(sprite);
  auto* layer = new LayerSmartObject(sprite, path);
  sprite->root()->addLayer(layer);

  auto* first = new Document;
  auto* replacement = new Document;
  LayerSmartObject::setDetachedDoc(path, first, timestamp);
  ASSERT_EQ(first, layer->linkedDoc());

  // Another layer replaces the source, and its on-disk version changes again
  // before this layer refreshes. The stale entry still owns the replacement.
  LayerSmartObject::setDetachedDoc(path, replacement, 1);
  ASSERT_EQ(nullptr, LayerSmartObject::getDetachedDoc(path));
  EXPECT_EQ(replacement, layer->linkedDoc());

  std::remove(path.c_str());
  LayerSmartObject::setDetachedDoc(path, nullptr);
  EXPECT_EQ(nullptr, layer->linkedDoc());
}

TEST(LayerSmartObject, ReloadSourceDoesNotResurrectClearedCels)
{
  const std::string srcPath = base::join_path(base::get_temp_path(), "ase_lso_reload_test.tmp");
  {
    std::ofstream ofs(srcPath, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(ofs.is_open());
    ofs << "stub";
  }

  color_t activeColor = rgba(255, 0, 0, 255);
  struct ScopedHooks {
    std::string path;
    ~ScopedHooks()
    {
      LayerSmartObject::setSourceDocLoader(nullptr);
      LayerSmartObject::clearDetachedDocsCache();
      std::remove(path.c_str());
    }
  } cleanup{ srcPath };

  LayerSmartObject::setSourceDocLoader([&activeColor](const std::string&) -> Document* {
    auto* srcDoc = new Document();
    auto* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
    srcSpr->setTotalFrames(frame_t(2));
    srcDoc->sprites().add(srcSpr);
    auto* srcLayer = new LayerImage(srcSpr);
    srcSpr->root()->addLayer(srcLayer);
    for (frame_t f = 0; f < 2; ++f) {
      ImageRef img(Image::create(IMAGE_RGB, 4, 4));
      clear_image(img.get(), activeColor);
      srcLayer->addCel(new Cel(f, img));
    }
    return srcDoc;
  });

  auto hostDoc = std::make_unique<Document>();
  auto* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
  hostSpr->setTotalFrames(frame_t(3));
  hostDoc->sprites().add(hostSpr);

  auto* smart = new LayerSmartObject(hostSpr, srcPath);
  hostSpr->root()->addLayer(smart);
  ASSERT_TRUE(smart->reloadSource(true));
  ASSERT_EQ(3, smart->cels().size());

  // 1. Partial clear (frame 0 removed, frames 1 & 2 remain) -> reloadSource(true) keeps frame 0
  //    absent while updating frames 1 & 2 to the modified source color.
  Cel* c0 = smart->cel(frame_t(0));
  ASSERT_NE(nullptr, c0);
  smart->removeCel(c0);
  delete c0;
  ASSERT_EQ(nullptr, smart->cel(frame_t(0)));
  ASSERT_EQ(2, smart->cels().size());

  activeColor = rgba(0, 255, 0, 255);
  ASSERT_TRUE(smart->reloadSource(true));
  EXPECT_EQ(nullptr, smart->cel(frame_t(0)));
  EXPECT_EQ(2, smart->cels().size());
  ASSERT_NE(nullptr, smart->cel(frame_t(1)));
  ASSERT_NE(nullptr, smart->cel(frame_t(2)));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(smart->cel(frame_t(1))->image(), 0, 0));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(smart->cel(frame_t(2))->image(), 0, 0));

  const UserData partialSavedUd = smart->userData();

  // 2. Full clear (0 cels left) -> reloadSource(true) in-memory does NOT resurrect any cel.
  for (frame_t f : { frame_t(1), frame_t(2) }) {
    Cel* c = smart->cel(f);
    ASSERT_NE(nullptr, c);
    smart->removeCel(c);
    delete c;
  }
  ASSERT_TRUE(smart->cels().empty());

  activeColor = rgba(0, 0, 255, 255);
  ASSERT_TRUE(smart->reloadSource(true));
  EXPECT_TRUE(smart->cels().empty());

  // A user-data replacement without the marker must not forget a full clear.
  UserData replacement = smart->userData();
  replacement.properties("smart_object").erase("had_cels");
  smart->setUserData(replacement);
  const UserData emptySavedUd = smart->userData();
  ASSERT_TRUE(emptySavedUd.propertiesMaps().at("smart_object").count("had_cels"));

  // 3. Simulated save & reopen with 0 cels -> persisted had_cels prevents resurrection on reload.
  {
    auto reopenedDoc = std::make_unique<Document>();
    auto* reopenedSpr = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
    reopenedSpr->setTotalFrames(frame_t(3));
    reopenedDoc->sprites().add(reopenedSpr);

    auto* reopenedSmart = new LayerSmartObject(reopenedSpr, "");
    reopenedSpr->root()->addLayer(reopenedSmart);
    reopenedSmart->setUserData(emptySavedUd);
    ASSERT_TRUE(reopenedSmart->cels().empty());

    ASSERT_TRUE(reopenedSmart->reloadSource(true));
    EXPECT_TRUE(reopenedSmart->cels().empty());
  }

  // 4. Simulated save & reopen with partial cels -> frame 0 remains null after reloadSource.
  {
    auto reopenedDoc = std::make_unique<Document>();
    auto* reopenedSpr = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
    reopenedSpr->setTotalFrames(frame_t(3));
    reopenedDoc->sprites().add(reopenedSpr);

    auto* reopenedSmart = new LayerSmartObject(reopenedSpr, "");
    reopenedSpr->root()->addLayer(reopenedSmart);
    reopenedSmart->setUserData(partialSavedUd);
    ImageRef placeholder(Image::create(IMAGE_RGB, 4, 4));
    reopenedSmart->addCel(new Cel(frame_t(1), placeholder));
    reopenedSmart->addCel(new Cel(frame_t(2), placeholder));

    activeColor = rgba(255, 255, 0, 255);
    ASSERT_TRUE(reopenedSmart->reloadSource(true));
    EXPECT_EQ(nullptr, reopenedSmart->cel(frame_t(0)));
    EXPECT_EQ(2, reopenedSmart->cels().size());
    EXPECT_EQ(rgba(255, 255, 0, 255), get_pixel(reopenedSmart->cel(frame_t(1))->image(), 0, 0));
    EXPECT_EQ(rgba(255, 255, 0, 255), get_pixel(reopenedSmart->cel(frame_t(2))->image(), 0, 0));
  }
}

TEST(LayerSmartObject, OverrideFrameDurationsUsesTopmostVisibleSource)
{
  auto srcDoc = std::make_unique<Document>();
  Sprite* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
  srcSpr->setTotalFrames(frame_t(3));
  srcSpr->setFrameDuration(frame_t(0), 50);
  srcSpr->setFrameDuration(frame_t(1), 120);
  srcSpr->setFrameDuration(frame_t(2), 200);
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);
  for (frame_t f = 0; f < 3; ++f) {
    ImageRef img(Image::create(IMAGE_RGB, 4, 4));
    clear_image(img.get(), rgba(255, 0, 0, 255));
    srcLayer->addCel(new Cel(f, img));
  }

  auto hostDoc = std::make_unique<Document>();
  Sprite* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
  hostSpr->setTotalFrames(frame_t(4));
  for (frame_t f = 0; f < 4; ++f)
    hostSpr->setFrameDuration(f, 100);
  hostDoc->sprites().add(hostSpr);

  auto makeSmart = [&]() {
    auto* smart = new LayerSmartObject(hostSpr, "");
    hostSpr->root()->addLayer(smart); // Added on top
    smart->setLinkedDoc(srcDoc.get());
    smart->setSourceSize(gfx::Size(4, 4));
    smart->syncPropertiesToUserData();
    smart->syncFrames(hostSpr->totalFrames());
    return smart;
  };
  LayerSmartObject* lower = makeSmart();
  LayerSmartObject* upper = makeSmart();
  upper->setTimelineMapping(TimelineMapping::Fixed); // Always source frame 0 (50 ms)

  auto durations = [&]() {
    std::vector<int> v;
    for (frame_t f = 0; f < hostSpr->totalFrames(); ++f)
      v.push_back(LayerSmartObject::frameDuration(hostSpr, f));
    return v;
  };
  auto sourceDurations = [&](const LayerSmartObject* sm) {
    std::vector<int> v;
    for (frame_t f = 0; f < hostSpr->totalFrames(); ++f)
      v.push_back(srcSpr->frameDuration(sm->mapTimelineFrame(f)));
    return v;
  };

  // Off by default: the host's own durations.
  EXPECT_FALSE(lower->overrideFrameDurations());
  EXPECT_EQ(std::vector<int>({ 100, 100, 100, 100 }), durations());

  // Only the lower one overrides: its source timing (Loop mapping).
  lower->setOverrideFrameDurations(true);
  EXPECT_EQ(sourceDurations(lower), durations());
  EXPECT_EQ(120, LayerSmartObject::frameDuration(hostSpr, frame_t(1)));
  // The stored host durations are unchanged.
  EXPECT_EQ(100, hostSpr->frameDuration(frame_t(1)));

  // Both override: the topmost decides.
  upper->setOverrideFrameDurations(true);
  EXPECT_EQ(std::vector<int>({ 50, 50, 50, 50 }), durations());

  // A hidden Smart Object does not decide.
  upper->setVisible(false);
  EXPECT_EQ(sourceDurations(lower), durations());

  // Nor does one without a cel in that frame.
  Cel* c1 = lower->cel(frame_t(1));
  ASSERT_NE(nullptr, c1);
  lower->removeCel(c1);
  delete c1;
  EXPECT_EQ(100, LayerSmartObject::frameDuration(hostSpr, frame_t(1)));

  // Persisted in user data, read back by setUserData(), and cloned.
  EXPECT_TRUE(std::get<bool>(lower->userData().properties("smart_object")["override_durations"]));
  UserData data = lower->userData();
  data.properties("smart_object")["override_durations"] = false;
  lower->setUserData(data);
  EXPECT_FALSE(lower->overrideFrameDurations());
  data.properties("smart_object")["override_durations"] = true;
  lower->setUserData(data);
  EXPECT_TRUE(lower->overrideFrameDurations());
  std::unique_ptr<LayerSmartObject> copy(lower->clone(hostSpr));
  EXPECT_TRUE(copy->overrideFrameDurations());
}

TEST(LayerSmartObject, KeptFramesUseHostDurationAndFollowFrames)
{
  auto srcDoc = std::make_unique<Document>();
  Sprite* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
  srcSpr->setTotalFrames(frame_t(1));
  srcSpr->setFrameDuration(frame_t(0), 300);
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);
  ImageRef img(Image::create(IMAGE_RGB, 4, 4));
  clear_image(img.get(), rgba(255, 0, 0, 255));
  srcLayer->addCel(new Cel(frame_t(0), img));

  auto hostDoc = std::make_unique<Document>();
  Sprite* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
  hostSpr->setTotalFrames(frame_t(4));
  for (frame_t f = 0; f < 4; ++f)
    hostSpr->setFrameDuration(f, 10 * (f + 1)); // 10, 20, 30, 40
  hostDoc->sprites().add(hostSpr);

  auto* smart = new LayerSmartObject(hostSpr, "");
  hostSpr->root()->addLayer(smart);
  smart->setLinkedDoc(srcDoc.get());
  smart->setSourceSize(gfx::Size(4, 4));
  smart->syncPropertiesToUserData();
  smart->syncFrames(hostSpr->totalFrames());
  smart->setOverrideFrameDurations(true);

  auto durations = [&]() {
    std::vector<int> v;
    for (frame_t f = 0; f < hostSpr->totalFrames(); ++f)
      v.push_back(LayerSmartObject::frameDuration(hostSpr, f));
    return v;
  };
  EXPECT_EQ(std::vector<int>({ 300, 300, 300, 300 }), durations());

  // Frame 2 keeps its own 30 ms.
  LayerSmartObject::setKeepsFrameDuration(hostSpr->userData(), frame_t(2), true);
  EXPECT_TRUE(LayerSmartObject::keepsFrameDuration(hostSpr, frame_t(2)));
  EXPECT_EQ(std::vector<int>({ 300, 300, 30, 300 }), durations());
  int src = 0;
  EXPECT_EQ(smart, LayerSmartObject::frameDurationSource(hostSpr, frame_t(2), &src));
  EXPECT_EQ(300, src);

  // Inserting a frame before it shifts the flag with the frame.
  hostSpr->addFrame(frame_t(0));
  EXPECT_FALSE(LayerSmartObject::keepsFrameDuration(hostSpr, frame_t(2)));
  EXPECT_TRUE(LayerSmartObject::keepsFrameDuration(hostSpr, frame_t(3)));

  // Removing a frame before it shifts it back.
  hostSpr->removeFrame(frame_t(0));
  EXPECT_TRUE(LayerSmartObject::keepsFrameDuration(hostSpr, frame_t(2)));

  // Removing the kept frame removes its flag.
  hostSpr->removeFrame(frame_t(2));
  EXPECT_TRUE(LayerSmartObject::keptDurationFrames(hostSpr->userData()).empty());

  // Clearing the flag cleans up the user data key.
  LayerSmartObject::setKeepsFrameDuration(hostSpr->userData(), frame_t(1), true);
  LayerSmartObject::setKeepsFrameDuration(hostSpr->userData(), frame_t(1), false);
  EXPECT_TRUE(LayerSmartObject::keptDurationFrames(hostSpr->userData()).empty());
}

// Reordering frames moves cels one by one, so a moved cel can land on a
// frame whose cel has not moved yet. moveCel() must not delete that cel
// (Reverse Frames over a Smart Object used to crash).
TEST(LayerSmartObject, MoveCelOntoOccupiedFrameKeepsBothCels)
{
  auto srcDoc = std::make_unique<Document>();
  Sprite* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
  srcSpr->setTotalFrames(frame_t(1));
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);
  ImageRef img(Image::create(IMAGE_RGB, 4, 4));
  clear_image(img.get(), rgba(255, 0, 0, 255));
  srcLayer->addCel(new Cel(frame_t(0), img));

  auto hostDoc = std::make_unique<Document>();
  Sprite* hostSpr = new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256);
  hostSpr->setTotalFrames(frame_t(3));
  hostDoc->sprites().add(hostSpr);

  auto* smart = new LayerSmartObject(hostSpr, "");
  hostSpr->root()->addLayer(smart);
  smart->setLinkedDoc(srcDoc.get());
  smart->setSourceSize(gfx::Size(4, 4));
  smart->syncPropertiesToUserData();
  smart->syncFrames(hostSpr->totalFrames());
  ASSERT_EQ(3, smart->getCelsCount());

  // Swap frames 0 and 1 the way DocApi::swapCel does.
  Cel* cel0 = smart->cel(frame_t(0));
  Cel* cel1 = smart->cel(frame_t(1));
  ASSERT_TRUE(cel0 && cel1 && cel0 != cel1);
  smart->moveCel(cel0, frame_t(1));
  EXPECT_EQ(3, smart->getCelsCount());
  EXPECT_EQ(smart, cel1->layer());
  smart->moveCel(cel1, frame_t(0));
  EXPECT_EQ(cel1, smart->cel(frame_t(0)));
  EXPECT_EQ(cel0, smart->cel(frame_t(1)));
  EXPECT_EQ(3, smart->getCelsCount());
}

int main(int argc, char** argv)
{
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
