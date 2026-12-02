// Aseprite Render Library
// Copyright (c) 2019-2023 Igara Studio S.A.
// Copyright (c) 2001-2018 David Capello
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include <gtest/gtest.h>

#include "render/render.h"

#include "doc/cel.h"
#include "doc/document.h"
#include "doc/image.h"
#include "doc/layer.h"
#include "doc/layer_smart_object.h"
#include "doc/palette.h"
#include "doc/primitives.h"

#include <memory>

using namespace doc;
using namespace render;

template<typename T>
class RenderAllModes : public testing::Test {
protected:
  RenderAllModes() {}
};

typedef testing::Types<RgbTraits, GrayscaleTraits, IndexedTraits> ImageAllTraits;
TYPED_TEST_SUITE(RenderAllModes, ImageAllTraits);

// a b
// c d
#define EXPECT_2X2_PIXELS(image, a, b, c, d)                                                       \
  EXPECT_EQ(a, get_pixel(image, 0, 0));                                                            \
  EXPECT_EQ(b, get_pixel(image, 1, 0));                                                            \
  EXPECT_EQ(c, get_pixel(image, 0, 1));                                                            \
  EXPECT_EQ(d, get_pixel(image, 1, 1))

// a b c d
// e f g h
// i j k l
// m n o p
#define EXPECT_4X4_PIXELS(image, a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p)                   \
  EXPECT_EQ(a, get_pixel(image, 0, 0));                                                            \
  EXPECT_EQ(b, get_pixel(image, 1, 0));                                                            \
  EXPECT_EQ(c, get_pixel(image, 2, 0));                                                            \
  EXPECT_EQ(d, get_pixel(image, 3, 0));                                                            \
  EXPECT_EQ(e, get_pixel(image, 0, 1));                                                            \
  EXPECT_EQ(f, get_pixel(image, 1, 1));                                                            \
  EXPECT_EQ(g, get_pixel(image, 2, 1));                                                            \
  EXPECT_EQ(h, get_pixel(image, 3, 1));                                                            \
  EXPECT_EQ(i, get_pixel(image, 0, 2));                                                            \
  EXPECT_EQ(j, get_pixel(image, 1, 2));                                                            \
  EXPECT_EQ(k, get_pixel(image, 2, 2));                                                            \
  EXPECT_EQ(l, get_pixel(image, 3, 2));                                                            \
  EXPECT_EQ(m, get_pixel(image, 0, 3));                                                            \
  EXPECT_EQ(n, get_pixel(image, 1, 3));                                                            \
  EXPECT_EQ(o, get_pixel(image, 2, 3));                                                            \
  EXPECT_EQ(p, get_pixel(image, 3, 3))

TEST(Render, Basic)
{
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  doc->sprites().add(Sprite::MakeStdSprite(ImageSpec(ColorMode::INDEXED, 2, 2)));

  Image* src = doc->sprite()->root()->firstLayer()->cel(0)->image();
  clear_image(src, 2);

  std::unique_ptr<Image> dst(Image::create(IMAGE_INDEXED, 2, 2));
  clear_image(dst.get(), 1);
  EXPECT_2X2_PIXELS(dst.get(), 1, 1, 1, 1);

  Render render;
  render.renderSprite(dst.get(), doc->sprite(), frame_t(0));
  EXPECT_2X2_PIXELS(dst.get(), 2, 2, 2, 2);
}

TYPED_TEST(RenderAllModes, CheckDefaultBackgroundMode)
{
  typedef TypeParam ImageTraits;

  std::shared_ptr<Document> doc = std::make_shared<Document>();
  doc->sprites().add(Sprite::MakeStdSprite(ImageSpec(ImageTraits::color_mode, 2, 2)));

  EXPECT_TRUE(!doc->sprite()->root()->firstLayer()->isBackground());
  Image* src = doc->sprite()->root()->firstLayer()->cel(0)->image();
  clear_image(src, 0);
  put_pixel(src, 1, 1, 1);

  std::unique_ptr<Image> dst(Image::create(ImageTraits::pixel_format, 2, 2));
  clear_image(dst.get(), 1);
  EXPECT_2X2_PIXELS(dst.get(), 1, 1, 1, 1);

  Render render;
  render.renderSprite(dst.get(), doc->sprite(), frame_t(0));
  // Default background mode is to set all pixels to transparent color
  EXPECT_2X2_PIXELS(dst.get(), 0, 0, 0, 1);
}

TEST(Render, DefaultBackgroundModeWithNonzeroTransparentIndex)
{
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  doc->sprites().add(Sprite::MakeStdSprite(ImageSpec(ColorMode::INDEXED, 2, 2)));
  doc->sprite()->setTransparentColor(2); // Transparent color is index 2

  EXPECT_TRUE(!doc->sprite()->root()->firstLayer()->isBackground());
  Image* src = doc->sprite()->root()->firstLayer()->cel(0)->image();
  clear_image(src, 2);
  put_pixel(src, 1, 1, 1);

  std::unique_ptr<Image> dst(Image::create(IMAGE_INDEXED, 2, 2));
  clear_image(dst.get(), 1);
  EXPECT_2X2_PIXELS(dst.get(), 1, 1, 1, 1);

  Render render;
  render.renderSprite(dst.get(), doc->sprite(), frame_t(0));
  EXPECT_2X2_PIXELS(dst.get(), 2, 2, 2, 1); // Indexed transparent

  dst.reset(Image::create(IMAGE_RGB, 2, 2));
  clear_image(dst.get(), 1);
  EXPECT_2X2_PIXELS(dst.get(), 1, 1, 1, 1);
  render.renderSprite(dst.get(), doc->sprite(), frame_t(0));
  color_t c1 = doc->sprite()->palette(0)->entry(1);
  EXPECT_NE(0, c1);
  EXPECT_2X2_PIXELS(dst.get(), 0, 0, 0, c1); // RGB transparent
}

TEST(Render, CheckeredBackground)
{
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  doc->sprites().add(Sprite::MakeStdSprite(ImageSpec(ColorMode::INDEXED, 4, 4)));

  std::unique_ptr<Image> dst(Image::create(IMAGE_INDEXED, 4, 4));
  clear_image(dst.get(), 0);

  Render render;
  BgOptions bg;
  bg.type = BgType::CHECKERED;
  bg.zoom = true;
  bg.colorPixelFormat = IMAGE_INDEXED;
  bg.color1 = 1;
  bg.color2 = 2;

  bg.stripeSize = gfx::Size(1, 1);
  render.setBgOptions(bg);
  render.renderSprite(dst.get(), doc->sprite(), frame_t(0));
  EXPECT_4X4_PIXELS(dst.get(), 1, 2, 1, 2, 2, 1, 2, 1, 1, 2, 1, 2, 2, 1, 2, 1);

  bg.stripeSize = gfx::Size(2, 2);
  render.setBgOptions(bg);
  render.renderSprite(dst.get(), doc->sprite(), frame_t(0));
  EXPECT_4X4_PIXELS(dst.get(), 1, 1, 2, 2, 1, 1, 2, 2, 2, 2, 1, 1, 2, 2, 1, 1);

  bg.stripeSize = gfx::Size(3, 3);
  render.setBgOptions(bg);
  render.renderSprite(dst.get(), doc->sprite(), frame_t(0));
  EXPECT_4X4_PIXELS(dst.get(), 1, 1, 1, 2, 1, 1, 1, 2, 1, 1, 1, 2, 2, 2, 2, 1);

  bg.stripeSize = gfx::Size(1, 1);
  render.setProjection(Projection(PixelRatio(1, 1), Zoom(2, 1)));
  render.setBgOptions(bg);
  render.renderSprite(dst.get(), doc->sprite(), frame_t(0));
  EXPECT_4X4_PIXELS(dst.get(), 1, 1, 2, 2, 1, 1, 2, 2, 2, 2, 1, 1, 2, 2, 1, 1);
}

TEST(Render, ZoomAndDstBounds)
{
  // Create this image:
  // 0 0 0
  // 0 4 4
  // 0 4 4
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  doc->sprites().add(Sprite::MakeStdSprite(ImageSpec(ColorMode::INDEXED, 3, 3)));
  Image* src = doc->sprite()->root()->firstLayer()->cel(0)->image();
  clear_image(src, 0);
  fill_rect(src, 1, 1, 2, 2, 4);

  std::unique_ptr<Image> dst(Image::create(IMAGE_INDEXED, 4, 4));
  clear_image(dst.get(), 0);

  Render render;
  BgOptions bg;
  bg.type = BgType::CHECKERED;
  bg.zoom = true;
  bg.colorPixelFormat = IMAGE_INDEXED;
  bg.color1 = 1;
  bg.color2 = 2;
  bg.stripeSize = gfx::Size(1, 1);
  render.setBgOptions(bg);

  render.renderSprite(dst.get(), doc->sprite(), frame_t(0), gfx::Clip(1, 1, 0, 0, 2, 2));
  EXPECT_4X4_PIXELS(dst.get(), 0, 0, 0, 0, 0, 1, 2, 0, 0, 2, 4, 0, 0, 0, 0, 0);
}

TEST(Render, BugWithMultiplesOf3ZoomFactors)
{
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  doc->sprites().add(Sprite::MakeStdSprite(ImageSpec(ColorMode::RGB, 4, 4)));
  Image* src = doc->sprite()->root()->firstLayer()->cel(0)->image();
  clear_image(src, 0);
  draw_line(src, 0, 0, 3, 3, rgba(255, 0, 0, 255));

  // Added other factors (like 1, 2, 4, etc.) too
  int zooms[] = { 1,  2,  3,  4,  6,  8,  9,  12, 15, 16, 18, 21, 24, 27, 30, 32, 33,
                  36, 39, 42, 45, 48, 51, 54, 57, 60, 63, 66, 69, 72, 75, 78, 81 };
  for (int zoom : zooms) {
    std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 4 * zoom, 4 * zoom));
    clear_image(dst.get(), 0);

    Render render;
    BgOptions bg;
    bg.type = BgType::CHECKERED;
    bg.zoom = false;
    bg.colorPixelFormat = IMAGE_RGB;
    bg.color1 = rgba(128, 128, 128, 255);
    bg.color2 = rgba(64, 64, 64, 255);
    bg.stripeSize = gfx::Size(2, 2);
    render.setBgOptions(bg);
    render.setProjection(Projection(PixelRatio(1, 1), Zoom(zoom, 1)));
    render.renderSprite(dst.get(),
                        doc->sprite(),
                        frame_t(0),
                        gfx::Clip(0, 0, 0, 0, 4 * zoom, 4 * zoom));

    for (int y = 0; y < dst->height(); ++y) {
      for (int x = 0; x < dst->width(); ++x) {
        color_t c = get_pixel(dst.get(), x, y);

        if (x / zoom == y / zoom) {
          EXPECT_EQ(c, rgba(255, 0, 0, 255)) << " zoom=" << zoom << " x=" << x << " y=" << y;
        }
        else {
          EXPECT_NE(c, rgba(255, 0, 0, 255)) << " zoom=" << zoom << " x=" << x << " y=" << y;

          int gridBg = ((x / 2) + (y / 2)) % 2;
          if (gridBg == 0) {
            EXPECT_EQ(c, rgba(128, 128, 128, 255)) << " zoom=" << zoom << " x=" << x << " y=" << y;
          }
          else {
            EXPECT_EQ(c, rgba(64, 64, 64, 255)) << " zoom=" << zoom << " x=" << x << " y=" << y;
          }
        }
      }
    }
  }
}

TEST(Render, SmartObjectPreviewDoesNotLeakToLinkedFrames)
{
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  Sprite* spr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
  spr->setTotalFrames(frame_t(2));
  doc->sprites().add(spr);

  auto* smart = new LayerSmartObject(spr, "");
  spr->root()->addLayer(smart);

  ImageRef celImg(Image::create(IMAGE_RGB, 2, 2));
  clear_image(celImg.get(), rgba(255, 0, 0, 255));
  Cel* cel0 = new Cel(frame_t(0), celImg);
  cel0->setPosition(0, 0);
  smart->addCel(cel0);
  smart->addCel(Cel::MakeLink(frame_t(1), cel0));

  ImageRef previewImg(Image::create(IMAGE_RGB, 2, 2));
  clear_image(previewImg.get(), rgba(0, 255, 0, 255));

  Render render;
  render.setPreviewImage(
    smart, frame_t(0), previewImg.get(), nullptr, gfx::Point(2, 0), BlendMode::NORMAL);

  // Rendering frame 1 (linked to frame 0) must NOT show frame 0's preview image.
  std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 4, 4));
  clear_image(dst.get(), 0);
  render.renderSprite(dst.get(), spr, frame_t(1));
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 0, 0));
  EXPECT_EQ(0u, get_pixel(dst.get(), 2, 0));

  // Rendering frame 0 with onionskin (frame 1 behind) must show preview on frame 0
  // at (2, 0) and linked frame 1's red pixels (NOT green) at (0, 0).
  OnionskinOptions onion(OnionskinType::MERGE);
  onion.prevFrames(0);
  onion.nextFrames(1);
  onion.opacityBase(255);
  onion.opacityStep(0);
  onion.position(OnionskinPosition::BEHIND);
  render.setOnionskin(onion);

  clear_image(dst.get(), 0);
  render.renderSprite(dst.get(), spr, frame_t(0));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(dst.get(), 2, 0));
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 0, 0));
}

TEST(Render, MultiplePreviewImagesRenderSimultaneously)
{
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  Sprite* spr = new Sprite(ImageSpec(ColorMode::RGB, 6, 6), 256);
  doc->sprites().add(spr);

  auto* smart1 = new LayerSmartObject(spr, "");
  auto* smart2 = new LayerSmartObject(spr, "");
  spr->root()->addLayer(smart1);
  spr->root()->addLayer(smart2);

  ImageRef orig1(Image::create(IMAGE_RGB, 2, 2));
  clear_image(orig1.get(), rgba(255, 0, 0, 255));
  auto* cel1 = new Cel(frame_t(0), orig1);
  cel1->setPosition(0, 0);
  smart1->addCel(cel1);

  ImageRef orig2(Image::create(IMAGE_RGB, 2, 2));
  clear_image(orig2.get(), rgba(0, 0, 255, 255));
  auto* cel2 = new Cel(frame_t(0), orig2);
  cel2->setPosition(0, 2);
  smart2->addCel(cel2);

  ImageRef prev1(Image::create(IMAGE_RGB, 2, 2));
  clear_image(prev1.get(), rgba(0, 255, 0, 255));
  ImageRef prev2(Image::create(IMAGE_RGB, 2, 2));
  clear_image(prev2.get(), rgba(255, 255, 0, 255));

  Render render;
  render.addPreviewImage(
    smart1, frame_t(0), prev1.get(), nullptr, gfx::Point(3, 0), BlendMode::NORMAL);
  render.addPreviewImage(
    smart2, frame_t(0), prev2.get(), nullptr, gfx::Point(3, 3), BlendMode::NORMAL);
  // Upsert same (layer, frame) updates position in-place without duplicating
  render.addPreviewImage(
    smart2, frame_t(0), prev2.get(), nullptr, gfx::Point(4, 3), BlendMode::NORMAL);

  std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 6, 6));
  clear_image(dst.get(), 0);
  render.renderSprite(dst.get(), spr, frame_t(0));

  EXPECT_EQ(0u, get_pixel(dst.get(), 0, 0));
  EXPECT_EQ(0u, get_pixel(dst.get(), 0, 2));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(dst.get(), 3, 0));
  EXPECT_EQ(rgba(255, 255, 0, 255), get_pixel(dst.get(), 4, 3));
  EXPECT_EQ(0u, get_pixel(dst.get(), 3, 3));
  EXPECT_EQ(gfx::Point(0, 0), cel1->position());
  EXPECT_EQ(gfx::Point(0, 2), cel2->position());
}

TEST(Render, MultipleSmartObjectPreviewsDoNotLeakToOnionskin)
{
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  Sprite* spr = new Sprite(ImageSpec(ColorMode::RGB, 6, 6), 256);
  spr->setTotalFrames(frame_t(2));
  doc->sprites().add(spr);

  auto* smart1 = new LayerSmartObject(spr, "");
  auto* smart2 = new LayerSmartObject(spr, "");
  spr->root()->addLayer(smart1);
  spr->root()->addLayer(smart2);

  ImageRef img1(Image::create(IMAGE_RGB, 2, 2));
  clear_image(img1.get(), rgba(255, 0, 0, 255));
  auto* cel1f0 = new Cel(frame_t(0), img1);
  cel1f0->setPosition(0, 0);
  smart1->addCel(cel1f0);
  smart1->addCel(Cel::MakeLink(frame_t(1), cel1f0));

  ImageRef img2(Image::create(IMAGE_RGB, 2, 2));
  clear_image(img2.get(), rgba(0, 0, 255, 255));
  auto* cel2f0 = new Cel(frame_t(0), img2);
  cel2f0->setPosition(0, 3);
  smart2->addCel(cel2f0);
  smart2->addCel(Cel::MakeLink(frame_t(1), cel2f0));

  ImageRef prev1(Image::create(IMAGE_RGB, 2, 2));
  clear_image(prev1.get(), rgba(0, 255, 0, 255));
  ImageRef prev2(Image::create(IMAGE_RGB, 2, 2));
  clear_image(prev2.get(), rgba(255, 255, 0, 255));

  Render render;
  render.addPreviewImage(
    smart1, frame_t(0), prev1.get(), nullptr, gfx::Point(3, 0), BlendMode::NORMAL);
  render.addPreviewImage(
    smart2, frame_t(0), prev2.get(), nullptr, gfx::Point(3, 3), BlendMode::NORMAL);

  std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 6, 6));
  clear_image(dst.get(), 0);
  render.renderSprite(dst.get(), spr, frame_t(1));
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 0, 0));
  EXPECT_EQ(rgba(0, 0, 255, 255), get_pixel(dst.get(), 0, 3));
  EXPECT_EQ(0u, get_pixel(dst.get(), 3, 0));
  EXPECT_EQ(0u, get_pixel(dst.get(), 3, 3));

  OnionskinOptions onion(OnionskinType::MERGE);
  onion.prevFrames(0);
  onion.nextFrames(1);
  onion.opacityBase(255);
  onion.opacityStep(0);
  onion.position(OnionskinPosition::BEHIND);
  render.setOnionskin(onion);

  clear_image(dst.get(), 0);
  render.renderSprite(dst.get(), spr, frame_t(0));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(dst.get(), 3, 0));
  EXPECT_EQ(rgba(255, 255, 0, 255), get_pixel(dst.get(), 3, 3));
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 0, 0));
  EXPECT_EQ(rgba(0, 0, 255, 255), get_pixel(dst.get(), 0, 3));
}

TEST(Render, ComposedGroupSmartObjectPreviewAndOnionskinIsolation)
{
  std::shared_ptr<Document> doc = std::make_shared<Document>();
  Sprite* spr = new Sprite(ImageSpec(ColorMode::RGB, 6, 6), 256);
  spr->setTotalFrames(frame_t(2));
  doc->sprites().add(spr);

  auto* grp = new LayerGroup(spr);
  grp->setName("Group");
  grp->setOpacity(255);
  spr->root()->addLayer(grp);

  auto* smart = new LayerSmartObject(spr, "");
  smart->setName("GroupedSO");
  grp->addLayer(smart);

  ImageRef img0(Image::create(IMAGE_RGB, 2, 2));
  clear_image(img0.get(), rgba(255, 0, 0, 255));
  auto* cel0 = new Cel(frame_t(0), img0);
  cel0->setPosition(0, 0);
  smart->addCel(cel0);
  smart->addCel(Cel::MakeLink(frame_t(1), cel0));

  ImageRef prev0(Image::create(IMAGE_RGB, 2, 2));
  clear_image(prev0.get(), rgba(0, 255, 0, 255));

  Render render;
  render.setComposeGroups(true);
  render.addPreviewImage(
    smart, frame_t(0), prev0.get(), nullptr, gfx::Point(3, 2), BlendMode::NORMAL);

  // Frame 1 (non-active linked frame, e.g. PreviewEditorWindow) must render original red at (0,0)
  std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 6, 6));
  clear_image(dst.get(), 0);
  render.renderSprite(dst.get(), spr, frame_t(1));
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 0, 0));
  EXPECT_EQ(0u, get_pixel(dst.get(), 3, 2));

  // Frame 0 with onionskin must show green preview at (3,2) and red onionskin at (0,0)
  OnionskinOptions onion(OnionskinType::MERGE);
  onion.prevFrames(0);
  onion.nextFrames(1);
  onion.opacityBase(255);
  onion.opacityStep(0);
  onion.position(OnionskinPosition::BEHIND);
  render.setOnionskin(onion);

  clear_image(dst.get(), 0);
  render.renderSprite(dst.get(), spr, frame_t(0));
  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(dst.get(), 3, 2));
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 0, 0));
}

int main(int argc, char** argv)
{
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
