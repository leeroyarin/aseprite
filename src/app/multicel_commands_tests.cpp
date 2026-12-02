// Aseprite
// Copyright (C) 2026  Igara Studio S.A.
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#define TEST_APP
#include "tests/app_test.h"

#include "app/app.h"
#include "app/cmd/set_mask.h"
#include "app/cmd/set_user_data.h"
#include "app/commands/command.h"
#include "app/commands/commands.h"
#include "app/commands/params.h"
#include "app/context.h"
#include "app/context_access.h"
#include "app/doc.h"
#include "app/doc_api.h"
#include "app/doc_undo.h"
#include "app/pref/preferences.h"
#include "app/tx.h"
#include "app/util/layer_utils.h"
#include "doc/cel.h"
#include "doc/document.h"
#include "doc/image.h"
#include "doc/layer.h"
#include "doc/layer_smart_object.h"
#include "doc/layer_tilemap.h"
#include "doc/mask.h"
#include "doc/primitives.h"
#include "doc/selected_frames.h"
#include "doc/selected_layers.h"
#include "doc/sprite.h"
#include "doc/tileset.h"
#include "doc/tilesets.h"
#include "view/range.h"

#include <cmath>
#include <memory>

using namespace app;
using namespace doc;

namespace {

std::unique_ptr<Document> make_solid_source_doc(int w, int h, color_t c)
{
  auto srcDoc = std::make_unique<Document>();
  auto* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, w, h), 256);
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);
  ImageRef srcImg(Image::create(IMAGE_RGB, w, h));
  clear_image(srcImg.get(), c);
  srcLayer->addCel(new Cel(frame_t(0), srcImg));
  return srcDoc;
}

Doc* create_host_doc(Context* ctx, int w, int h, int frames)
{
  Params params;
  params.set("width", std::to_string(w).c_str());
  params.set("height", std::to_string(h).c_str());
  ctx->executeCommand(Commands::instance()->byId(CommandId::NewFile()), params);
  Doc* doc = ctx->activeDocument();
  EXPECT_NE(nullptr, doc);
  if (doc && frames > 1) {
    doc->sprite()->setTotalFrames(frame_t(frames));
  }
  return doc;
}

void close_doc_quietly(Context* ctx, Doc* doc)
{
  if (!doc)
    return;
  ctx->setActiveDocument(doc);
  ctx->executeCommand(Commands::instance()->byId(CommandId::CloseFile()));
}

} // namespace

TEST(MultiCelCommands, ExpandRangeGroupsHandlesPropagatedVsExplicitGroup)
{
  auto doc = std::make_unique<Doc>(new Sprite(ImageSpec(ColorMode::RGB, 16, 16), 256));
  Sprite* spr = doc->sprite();
  auto* grp = new LayerGroup(spr);
  auto* childA = new LayerImage(spr);
  auto* childB = new LayerImage(spr);
  spr->root()->addLayer(grp);
  grp->addLayer(childA);
  grp->addLayer(childB);

  ImageRef imgA(Image::create(IMAGE_RGB, 4, 4));
  clear_image(imgA.get(), rgba(255, 0, 0, 255));
  childA->addCel(new Cel(frame_t(0), imgA));

  ImageRef imgB(Image::create(IMAGE_RGB, 4, 4));
  clear_image(imgB.get(), rgba(0, 255, 0, 255));
  childB->addCel(new Cel(frame_t(0), imgB));

  // 1. Explicit group selection -> expands to both childA and childB
  {
    view::RealRange range;
    range.startRange(grp, frame_t(0), view::Range::kCels);
    range.endRange(grp, frame_t(0));
    const CelList cels = get_unique_cels_to_edit_pixels_expanded(spr, range);
    EXPECT_EQ(2, cels.size());
  }

  // 2. Propagated parent group + childA (as from GUI Timeline) -> must NOT leak childB
  {
    view::RealRange range;
    range.startRange(childA, frame_t(0), view::Range::kCels);
    range.endRange(childA, frame_t(0));
    range.selectLayer(grp);
    const CelList cels = get_unique_cels_to_edit_pixels_expanded(spr, range);
    ASSERT_EQ(1, cels.size());
    EXPECT_EQ(childA, cels.front()->layer());
  }

  doc->close();
}

TEST(MultiCelCommands, RotateAndFlipMultiFrameAndWholeSpriteSmartObject)
{
  auto srcDoc = make_solid_source_doc(16, 32, rgba(255, 0, 0, 255));

  Context* ctx = App::instance()->context();
  Doc* doc = create_host_doc(ctx, 64, 64, 3);
  ASSERT_NE(nullptr, doc);
  Sprite* spr = doc->sprite();

  auto* norm = static_cast<LayerImage*>(spr->root()->firstLayer());
  ImageRef normImg(Image::create(IMAGE_RGB, 16, 32));
  clear_image(normImg.get(), rgba(0, 255, 0, 255));
  Cel* normCel0 = norm->cel(frame_t(0));
  ASSERT_NE(nullptr, normCel0);
  normCel0->data()->setImage(normImg, norm);
  normCel0->setPosition(16, 8);

  auto* so = new LayerSmartObject(spr, "");
  so->setName("SO");
  spr->root()->addLayer(so);
  so->setLinkedDoc(srcDoc.get());
  so->setSourceSize(gfx::Size(16, 32));
  so->setPosition(16.0, 8.0);
  so->syncPropertiesToUserData();
  so->renderAllCels();

  auto* lockedGrp = new LayerGroup(spr);
  lockedGrp->setEditable(false);
  spr->root()->addLayer(lockedGrp);
  auto* soLocked = new LayerSmartObject(spr, "");
  lockedGrp->addLayer(soLocked);
  soLocked->setLinkedDoc(srcDoc.get());
  soLocked->setSourceSize(gfx::Size(16, 32));
  soLocked->setPosition(16.0, 8.0);
  soLocked->syncPropertiesToUserData();
  soLocked->renderAllCels();

  auto* soHidden = new LayerSmartObject(spr, "");
  soHidden->setVisible(false);
  spr->root()->addLayer(soHidden);
  soHidden->setLinkedDoc(srcDoc.get());
  soHidden->setSourceSize(gfx::Size(16, 32));
  soHidden->setPosition(16.0, 8.0);
  soHidden->syncPropertiesToUserData();
  soHidden->renderAllCels();

  // 1. target="mask" Rotate 90 on frames {1, 2}
  {
    view::RealRange range;
    SelectedLayers selLayers;
    selLayers.insert(so);
    selLayers.insert(soLocked);
    selLayers.insert(soHidden);
    SelectedFrames selFrames;
    selFrames.insert(frame_t(1));
    selFrames.insert(frame_t(2));
    range.setSelectedLayers(selLayers);
    range.setSelectedFrames(selFrames);
    range.setType(view::Range::kCels);
    ctx->setActiveLayer(soLocked);
    ctx->setActiveFrame(frame_t(1));
    ctx->setRange(range);

    Params p;
    p.set("target", "mask");
    p.set("angle", "90");
    p.set("ui", "false");
    Command* rotCmd = Commands::instance()->byId(CommandId::Rotate());
    ctx->updateFlags();
    rotCmd->loadParams(p);
    EXPECT_TRUE(rotCmd->isEnabled(ctx));
    ctx->executeCommand(rotCmd, p);
    EXPECT_EQ(CommandResult::kOk, ctx->commandResult().type());

    EXPECT_DOUBLE_EQ(0.0, so->transformForFrame(frame_t(0)).angle);
    EXPECT_DOUBLE_EQ(90.0, so->transformForFrame(frame_t(1)).angle);
    EXPECT_DOUBLE_EQ(90.0, so->transformForFrame(frame_t(2)).angle);
    EXPECT_EQ(32, so->cel(frame_t(1))->image()->width());
    EXPECT_EQ(16, so->cel(frame_t(1))->image()->height());
    EXPECT_DOUBLE_EQ(0.0, soLocked->transformForFrame(frame_t(1)).angle);
    EXPECT_DOUBLE_EQ(0.0, soHidden->transformForFrame(frame_t(1)).angle);

    // Undo / Redo
    ctx->executeCommand(Commands::instance()->byId(CommandId::Undo()));
    EXPECT_DOUBLE_EQ(0.0, so->transformForFrame(frame_t(1)).angle);
    EXPECT_EQ(16, so->cel(frame_t(1))->image()->width());
    ctx->executeCommand(Commands::instance()->byId(CommandId::Redo()));
    EXPECT_DOUBLE_EQ(90.0, so->transformForFrame(frame_t(1)).angle);
  }

  // 2. target="mask" Flip Horizontal on frame {1} (composes angle=90 -> -90, flipH=true)
  {
    view::RealRange range;
    range.startRange(so, frame_t(1), view::Range::kCels);
    range.endRange(so, frame_t(1));
    ctx->setActiveLayer(so);
    ctx->setActiveFrame(frame_t(1));
    ctx->setRange(range);

    Params p;
    p.set("target", "mask");
    p.set("orientation", "horizontal");
    ctx->executeCommand(Commands::instance()->byId(CommandId::Flip()), p);

    const auto tr1 = so->transformForFrame(frame_t(1));
    EXPECT_TRUE(tr1.flipH);
    EXPECT_DOUBLE_EQ(-90.0, tr1.angle);
    EXPECT_FALSE(so->transformForFrame(frame_t(2)).flipH);
    EXPECT_DOUBLE_EQ(90.0, so->transformForFrame(frame_t(2)).angle);
  }

  // 3. Whole-sprite Rotate 90 updates global + all frame transforms matching normal cel bounds
  {
    ctx->setRange(view::RealRange());
    Params p;
    p.set("angle", "90");
    p.set("ui", "false");
    ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), p);

    EXPECT_EQ(norm->cel(frame_t(0))->bounds(), so->cel(frame_t(0))->bounds());
    EXPECT_DOUBLE_EQ(90.0, so->angle());
    EXPECT_DOUBLE_EQ(0.0, so->transformForFrame(frame_t(1)).angle);
    EXPECT_DOUBLE_EQ(180.0, so->transformForFrame(frame_t(2)).angle);
    EXPECT_EQ(16, so->cel(frame_t(2))->image()->width());
    EXPECT_EQ(32, so->cel(frame_t(2))->image()->height());

    // Undo whole-sprite Rotate restores pre-rotation state
    ctx->executeCommand(Commands::instance()->byId(CommandId::Undo()));
    EXPECT_EQ(gfx::Rect(16, 8, 16, 32), so->cel(frame_t(0))->bounds());
    EXPECT_DOUBLE_EQ(-90.0, so->transformForFrame(frame_t(1)).angle);
    EXPECT_DOUBLE_EQ(90.0, so->transformForFrame(frame_t(2)).angle);
  }

  // 4. Whole-sprite Flip Vertical updates global + all frame transforms matching normal cel bounds
  {
    Params p;
    p.set("orientation", "vertical");
    ctx->executeCommand(Commands::instance()->byId(CommandId::Flip()), p);

    EXPECT_EQ(norm->cel(frame_t(0))->bounds(), so->cel(frame_t(0))->bounds());
    EXPECT_TRUE(so->flipV());
    EXPECT_TRUE(so->transformForFrame(frame_t(1)).flipV);
    EXPECT_DOUBLE_EQ(90.0, so->transformForFrame(frame_t(1)).angle);
    EXPECT_DOUBLE_EQ(-90.0, so->transformForFrame(frame_t(2)).angle);

    ctx->executeCommand(Commands::instance()->byId(CommandId::Undo()));
    EXPECT_EQ(gfx::Rect(16, 8, 16, 32), so->cel(frame_t(0))->bounds());
    EXPECT_FALSE(so->flipV());
  }

  close_doc_quietly(ctx, doc);
}

TEST(MultiCelCommands, FillAndStrokeMultiCelRangeAndGroupExpansion)
{
  auto srcDoc = make_solid_source_doc(4, 4, rgba(255, 0, 0, 255));

  Context* ctx = App::instance()->context();
  Doc* doc = create_host_doc(ctx, 16, 16, 3);
  ASSERT_NE(nullptr, doc);
  Sprite* spr = doc->sprite();

  auto* n1 = static_cast<LayerImage*>(spr->root()->firstLayer());
  n1->setName("N1");
  ImageRef img1(Image::create(IMAGE_RGB, 16, 16));
  clear_image(img1.get(), rgba(0, 0, 0, 0));
  n1->cel(frame_t(0))->data()->setImage(img1, n1);
  n1->addCel(Cel::MakeLink(frame_t(1), n1->cel(frame_t(0))));

  auto* grp = new LayerGroup(spr);
  grp->setName("Group");
  spr->root()->addLayer(grp);

  auto* n2 = new LayerImage(spr);
  n2->setName("N2");
  grp->addLayer(n2);
  ImageRef img2(Image::create(IMAGE_RGB, 16, 16));
  clear_image(img2.get(), rgba(0, 0, 0, 0));
  n2->addCel(new Cel(frame_t(0), img2));
  // Frame 1 on n2 intentionally left empty (nullptr)

  auto* lockedGrp = new LayerGroup(spr);
  lockedGrp->setEditable(false);
  spr->root()->addLayer(lockedGrp);
  auto* nLocked = new LayerImage(spr);
  lockedGrp->addLayer(nLocked);
  ImageRef imgLocked(Image::create(IMAGE_RGB, 16, 16));
  clear_image(imgLocked.get(), rgba(0, 0, 0, 0));
  nLocked->addCel(new Cel(frame_t(0), imgLocked));

  auto* nHidden = new LayerImage(spr);
  nHidden->setVisible(false);
  spr->root()->addLayer(nHidden);
  ImageRef imgHidden(Image::create(IMAGE_RGB, 16, 16));
  clear_image(imgHidden.get(), rgba(0, 0, 0, 0));
  nHidden->addCel(new Cel(frame_t(0), imgHidden));

  auto* so = new LayerSmartObject(spr, "");
  spr->root()->addLayer(so);
  so->setLinkedDoc(srcDoc.get());
  so->setSourceSize(gfx::Size(4, 4));
  so->syncPropertiesToUserData();
  so->renderAllCels();

  // Set visible mask [2, 2, 6, 6]
  {
    ContextWriter writer(ctx);
    Tx tx(writer, "Mask");
    Mask m;
    m.replace(gfx::Rect(2, 2, 6, 6));
    tx(new cmd::SetMask(doc, &m));
    tx.commit();
  }

  Preferences::instance().colorBar.fgColor(app::Color::fromRgb(0, 0, 255, 255));

  // Mixed selection with SO active
  view::RealRange range;
  SelectedLayers selLayers;
  selLayers.insert(n1);
  selLayers.insert(n2);
  selLayers.insert(nLocked);
  selLayers.insert(nHidden);
  selLayers.insert(so);
  SelectedFrames selFrames;
  selFrames.insert(frame_t(0));
  selFrames.insert(frame_t(1));
  range.setSelectedLayers(selLayers);
  range.setSelectedFrames(selFrames);
  range.setType(view::Range::kCels);
  ctx->setActiveLayer(so);
  ctx->setActiveFrame(frame_t(0));
  ctx->setRange(range);

  Command* fillCmd = Commands::instance()->byId(CommandId::Fill());
  ctx->updateFlags();
  ASSERT_TRUE(fillCmd->isEnabled(ctx));
  ctx->executeCommand(fillCmd);
  EXPECT_EQ(CommandResult::kOk, ctx->commandResult().type());

  const color_t blue = rgba(0, 0, 255, 255);
  EXPECT_EQ(blue, get_pixel(n1->cel(frame_t(0))->image(), 2 - n1->cel(frame_t(0))->x(),
                            2 - n1->cel(frame_t(0))->y()));
  EXPECT_EQ(n1->cel(frame_t(0))->data()->id(), n1->cel(frame_t(1))->data()->id());
  EXPECT_NE(nullptr, n2->cel(frame_t(0)));
  EXPECT_EQ(blue, get_pixel(n2->cel(frame_t(0))->image(), 2 - n2->cel(frame_t(0))->x(),
                            2 - n2->cel(frame_t(0))->y()));
  EXPECT_EQ(nullptr, n2->cel(frame_t(1))); // Sparse empty cel preserved
  EXPECT_EQ(0u, get_pixel(nLocked->cel(frame_t(0))->image(), 3, 3));
  EXPECT_EQ(0u, get_pixel(nHidden->cel(frame_t(0))->image(), 3, 3));
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(so->cel(frame_t(0))->image(), 0, 0));

  // 1-step Undo reverts Fill across both n1 and n2
  ctx->executeCommand(Commands::instance()->byId(CommandId::Undo()));
  ASSERT_NE(nullptr, n1->cel(frame_t(0)));
  ASSERT_NE(nullptr, n2->cel(frame_t(0)));
  EXPECT_EQ(0u, get_pixel(n1->cel(frame_t(0))->image(), 2 - n1->cel(frame_t(0))->x(),
                          2 - n1->cel(frame_t(0))->y()));
  EXPECT_EQ(0u, get_pixel(n2->cel(frame_t(0))->image(), 2 - n2->cel(frame_t(0))->x(),
                          2 - n2->cel(frame_t(0))->y()));

  // 1-step Redo restores Fill
  ctx->executeCommand(Commands::instance()->byId(CommandId::Redo()));
  EXPECT_NE(nullptr, n1->cel(frame_t(0)));
  EXPECT_NE(nullptr, n2->cel(frame_t(0)));

  // Explicit LayerGroup range with Stroke
  Preferences::instance().colorBar.fgColor(app::Color::fromRgb(0, 255, 0, 255));
  view::RealRange grpRange;
  grpRange.startRange(grp, frame_t(0), view::Range::kCels);
  grpRange.endRange(grp, frame_t(0));
  ctx->setActiveLayer(grp);
  ctx->setRange(grpRange);

  Command* strokeCmd = Commands::instance()->byId(CommandId::Stroke());
  ctx->updateFlags();
  ASSERT_TRUE(strokeCmd->isEnabled(ctx));
  ctx->executeCommand(strokeCmd);
  EXPECT_EQ(CommandResult::kOk, ctx->commandResult().type());

  const color_t green = rgba(0, 255, 0, 255);
  EXPECT_EQ(green, get_pixel(n2->cel(frame_t(0))->image(), 2 - n2->cel(frame_t(0))->x(),
                             2 - n2->cel(frame_t(0))->y()));
  EXPECT_EQ(blue, get_pixel(n2->cel(frame_t(0))->image(), 4 - n2->cel(frame_t(0))->x(),
                            4 - n2->cel(frame_t(0))->y()));
  // n1 outside grp was not stroked
  EXPECT_EQ(blue, get_pixel(n1->cel(frame_t(0))->image(), 2 - n1->cel(frame_t(0))->x(),
                            2 - n1->cel(frame_t(0))->y()));

  close_doc_quietly(ctx, doc);
}

TEST(MultiCelCommands, WholeSpriteRotateAndFlipScaledSmartObjectParity)
{
  auto makeAsymmetricSource = [](int w, int h) {
    auto srcDoc = std::make_unique<Document>();
    auto* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, w, h), 256);
    srcDoc->sprites().add(srcSpr);
    auto* srcLayer = new LayerImage(srcSpr);
    srcSpr->root()->addLayer(srcLayer);
    ImageRef srcImg(Image::create(IMAGE_RGB, w, h));
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        put_pixel(srcImg.get(),
                  x,
                  y,
                  rgba(uint8_t(30 + x * 40), uint8_t(50 + y * 35), uint8_t(200 - x * 20), 255));
      }
    }
    srcLayer->addCel(new Cel(frame_t(0), srcImg));
    return srcDoc;
  };

  auto src3x5 = makeAsymmetricSource(3, 5);
  auto src1x1 = makeAsymmetricSource(1, 1);
  auto src4x6 = makeAsymmetricSource(4, 6);

  Context* ctx = App::instance()->context();
  Doc* doc = create_host_doc(ctx, 48, 64, 2);
  ASSERT_NE(nullptr, doc);
  Sprite* spr = doc->sprite();

  struct Pair {
    LayerSmartObject* so;
    LayerImage* ref;
    bool checkFullBounds;
    bool checkPixels;
  };
  std::vector<Pair> pairs;

  auto addPair = [&](const char* name,
                     Document* srcDoc,
                     gfx::Size srcSize,
                     const LayerSmartObject::FrameTransform& tr0,
                     const LayerSmartObject::FrameTransform* tr1,
                     bool checkFullBounds,
                     bool checkPixels,
                     gfx::PointF pivot = gfx::PointF(0.5, 0.5)) {
    auto* so = new LayerSmartObject(spr, "");
    so->setName(name);
    spr->root()->addLayer(so);
    so->setLinkedDoc(srcDoc);
    so->setSourceSize(srcSize);
    so->setPivot(pivot);
    so->setPosition(tr0.position);
    so->setScale(tr0.scale);
    so->setAngle(tr0.angle);
    so->setFlipH(tr0.flipH);
    so->setFlipV(tr0.flipV);
    so->syncPropertiesToUserData();
    if (tr1) {
      UserData ud = so->userData();
      so->writeFrameTransform(ud, frame_t(1), *tr1);
      so->setUserData(ud);
    }
    so->renderAllCels();

    auto* ref = new LayerImage(spr);
    ref->setName(std::string("Ref_") + name);
    spr->root()->addLayer(ref);
    for (frame_t f = 0; f < spr->totalFrames(); ++f) {
      const Cel* sc = so->cel(f);
      EXPECT_NE(nullptr, sc);
      if (sc && sc->image()) {
        ImageRef copy(Image::createCopy(sc->image()));
        Cel* rc = new Cel(f, copy);
        rc->setPosition(sc->position());
        ref->addCel(rc);
      }
    }
    pairs.push_back({ so, ref, checkFullBounds, checkPixels });
  };

  LayerSmartObject::FrameTransform tr3x5f0{
    gfx::PointF(10.0, 12.0), gfx::PointF(2.0, 1.0), 0.0, false, false
  };
  LayerSmartObject::FrameTransform tr3x5f1{
    gfx::PointF(8.0, 9.0), gfx::PointF(1.0, 3.0), 0.0, false, false
  };
  addPair("SO_3x5_scaled", src3x5.get(), gfx::Size(3, 5), tr3x5f0, &tr3x5f1, true, true);

  LayerSmartObject::FrameTransform tr1x1{
    gfx::PointF(5.0, 7.0), gfx::PointF(3.0, 2.0), 0.0, false, false
  };
  addPair("SO_1x1_scaled", src1x1.get(), gfx::Size(1, 1), tr1x1, nullptr, true, true);

  LayerSmartObject::FrameTransform trPre90{
    gfx::PointF(20.0, 15.0), gfx::PointF(2.0, 1.0), 90.0, true, false
  };
  addPair("SO_pre_rot90", src3x5.get(), gfx::Size(3, 5), trPre90, nullptr, true, true);

  LayerSmartObject::FrameTransform trPivotNegInt{
    gfx::PointF(14.0, 16.0), gfx::PointF(-2.0, 2.0), -90.0, false, true
  };
  addPair("SO_pivot_neg_scale",
          src4x6.get(),
          gfx::Size(4, 6),
          trPivotNegInt,
          nullptr,
          true,
          true,
          gfx::PointF(0.25, 0.75));

  LayerSmartObject::FrameTransform trPivotFrac{
    gfx::PointF(14.0, 16.0), gfx::PointF(-2.0, 1.5), -90.0, false, true
  };
  addPair("SO_pivot_frac_scale",
          src4x6.get(),
          gfx::Size(4, 6),
          trPivotFrac,
          nullptr,
          true,
          false,
          gfx::PointF(0.25, 0.75));

  LayerSmartObject::FrameTransform trPre45{
    gfx::PointF(18.0, 22.0), gfx::PointF(2.5, 1.5), 45.0, false, true
  };
  addPair("SO_pre_rot45", src4x6.get(), gfx::Size(4, 6), trPre45, nullptr, false, false);

  auto checkParity = [&](const char* step) {
    for (const auto& p : pairs) {
      for (frame_t f = 0; f < spr->totalFrames(); ++f) {
        ASSERT_NE(nullptr, p.so->cel(f)) << step << " " << p.so->name() << " f=" << f;
        ASSERT_NE(nullptr, p.ref->cel(f)) << step << " " << p.ref->name() << " f=" << f;
        if (p.checkFullBounds) {
          ASSERT_EQ(p.ref->cel(f)->bounds(), p.so->cel(f)->bounds())
            << step << " " << p.so->name() << " f=" << f;
          if (p.checkPixels) {
            const Image* refImg = p.ref->cel(f)->image();
            const Image* soImg = p.so->cel(f)->image();
            ASSERT_EQ(refImg->size(), soImg->size());
            for (int y = 0; y < refImg->height(); ++y) {
              for (int x = 0; x < refImg->width(); ++x) {
                ASSERT_EQ(get_pixel(refImg, x, y), get_pixel(soImg, x, y))
                  << step << " " << p.so->name() << " f=" << f << " (" << x << "," << y << ")";
              }
            }
          }
        }
        else {
          EXPECT_EQ(p.ref->cel(f)->position(), p.so->cel(f)->position())
            << step << " " << p.so->name() << " f=" << f;
        }
      }
    }
  };

  auto runRotate = [&](const char* angle) {
    Params p;
    p.set("angle", angle);
    p.set("ui", "false");
    ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), p);
  };
  auto runFlip = [&](const char* orientation) {
    Params p;
    p.set("orientation", orientation);
    ctx->executeCommand(Commands::instance()->byId(CommandId::Flip()), p);
  };

  ctx->setRange(view::RealRange());
  runRotate("90");
  checkParity("Rotate 90");

  runRotate("-90");
  checkParity("Rotate -90");

  runRotate("180");
  checkParity("Rotate 180");

  runFlip("horizontal");
  checkParity("Flip H");

  runFlip("vertical");
  checkParity("Flip V");

  // Undo all 5 steps and verify parity at every step
  for (int i = 0; i < 5; ++i) {
    ctx->executeCommand(Commands::instance()->byId(CommandId::Undo()));
    checkParity(("Undo " + std::to_string(i)).c_str());
  }

  // Redo all 5 steps and verify parity at every step
  for (int i = 0; i < 5; ++i) {
    ctx->executeCommand(Commands::instance()->byId(CommandId::Redo()));
    checkParity(("Redo " + std::to_string(i)).c_str());
  }

  close_doc_quietly(ctx, doc);
}

TEST(MultiCelCommands, RotateMaskAfterCutDoesNotResurrectSmartObjectCel)
{
  auto srcDoc = make_solid_source_doc(4, 6, rgba(255, 0, 0, 255));

  Context* ctx = App::instance()->context();
  Doc* doc = create_host_doc(ctx, 32, 32, 3);
  ASSERT_NE(nullptr, doc);
  Sprite* spr = doc->sprite();

  auto* so = new LayerSmartObject(spr, "");
  so->setName("SO_Cut");
  spr->root()->addLayer(so);
  so->setLinkedDoc(srcDoc.get());
  so->setSourceSize(gfx::Size(4, 6));
  so->setPosition(4.0, 4.0);
  so->syncPropertiesToUserData();
  so->renderAllCels();
  ASSERT_NE(nullptr, so->cel(frame_t(0)));
  ASSERT_NE(nullptr, so->cel(frame_t(1)));
  ASSERT_NE(nullptr, so->cel(frame_t(2)));

  // Cut frame 0 (matching Timeline::onCut -> DocApi::clearCel)
  {
    ContextWriter writer(ctx);
    Tx tx(writer, "Cut SO Cel");
    DocApi api = doc->getApi(tx);
    api.clearCel(so, frame_t(0));
    tx.commit();
  }
  ASSERT_EQ(nullptr, so->cel(frame_t(0)));

  // Rotate frame 1 with target="mask"
  view::RealRange range;
  range.startRange(so, frame_t(1), view::Range::kCels);
  range.endRange(so, frame_t(1));
  ctx->setActiveLayer(so);
  ctx->setActiveFrame(frame_t(1));
  ctx->setRange(range);

  Params rotMaskParams;
  rotMaskParams.set("target", "mask");
  rotMaskParams.set("angle", "90");
  rotMaskParams.set("ui", "false");
  ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), rotMaskParams);

  EXPECT_EQ(nullptr, so->cel(frame_t(0)));
  ASSERT_NE(nullptr, so->cel(frame_t(1)));
  EXPECT_EQ(gfx::Size(6, 4), so->cel(frame_t(1))->image()->size());
  EXPECT_DOUBLE_EQ(90.0, so->transformForFrame(frame_t(1)).angle);
  ASSERT_NE(nullptr, so->cel(frame_t(2)));
  EXPECT_EQ(gfx::Size(4, 6), so->cel(frame_t(2))->image()->size());

  // Flip frame 1 with target="mask"
  Params flipMaskParams;
  flipMaskParams.set("target", "mask");
  flipMaskParams.set("orientation", "horizontal");
  ctx->executeCommand(Commands::instance()->byId(CommandId::Flip()), flipMaskParams);
  EXPECT_EQ(nullptr, so->cel(frame_t(0)));
  EXPECT_TRUE(so->transformForFrame(frame_t(1)).flipH);

  // Whole-sprite Rotate must also NOT resurrect cut frame 0
  ctx->setRange(view::RealRange());
  Params rotSpriteParams;
  rotSpriteParams.set("angle", "90");
  rotSpriteParams.set("ui", "false");
  ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), rotSpriteParams);
  EXPECT_EQ(nullptr, so->cel(frame_t(0)));
  ASSERT_NE(nullptr, so->cel(frame_t(1)));
  EXPECT_EQ(gfx::Size(4, 6), so->cel(frame_t(1))->image()->size());

  // Undo whole-sprite Rotate, Flip mask, Rotate mask -> frame 0 remains nullptr
  for (int i = 0; i < 3; ++i) {
    ctx->executeCommand(Commands::instance()->byId(CommandId::Undo()));
    EXPECT_EQ(nullptr, so->cel(frame_t(0)));
  }

  // Undo Cut restores frame 0
  ctx->executeCommand(Commands::instance()->byId(CommandId::Undo()));
  EXPECT_NE(nullptr, so->cel(frame_t(0)));

  close_doc_quietly(ctx, doc);
}

TEST(MultiCelCommands, MoveMaskZeroDeltaNoOpAndTilemapGuard)
{
  Context* ctx = App::instance()->context();
  Doc* doc = create_host_doc(ctx, 16, 16, 1);
  ASSERT_NE(nullptr, doc);
  Sprite* spr = doc->sprite();

  auto* norm = static_cast<LayerImage*>(spr->root()->firstLayer());
  ImageRef normImg(Image::create(IMAGE_RGB, 16, 16));
  clear_image(normImg.get(), 0);
  put_pixel(normImg.get(), 2, 2, rgba(255, 0, 0, 255));
  norm->cel(frame_t(0))->data()->setImage(normImg, norm);

  const tileset_index tsi = spr->tilesets()->add(new Tileset(spr, Grid(gfx::Size(8, 8)), 2));
  auto* tm = new LayerTilemap(spr, tsi);
  spr->root()->addLayer(tm);
  ImageRef tmImg(Image::create(IMAGE_TILEMAP, 2, 2));
  clear_image(tmImg.get(), 0);
  put_pixel(tmImg.get(), 0, 0, 1);
  put_pixel(tmImg.get(), 1, 1, 1);
  tm->addCel(new Cel(frame_t(0), tmImg));

  {
    ContextWriter writer(ctx);
    Tx tx(writer, "Mask");
    Mask m;
    m.replace(gfx::Rect(0, 0, 16, 16));
    tx(new cmd::SetMask(doc, &m));
    tx.commit();
  }

  // 1. Tilemap-only MoveMask(wrap=true) must be disabled
  {
    view::RealRange range;
    range.startRange(tm, frame_t(0), view::Range::kCels);
    range.endRange(tm, frame_t(0));
    ctx->setActiveLayer(tm);
    ctx->setActiveFrame(frame_t(0));
    ctx->setRange(range);
    ctx->updateFlags();

    Params p;
    p.set("target", "content");
    p.set("direction", "right");
    p.set("units", "pixel");
    p.set("quantity", "4");
    p.set("wrap", "true");
    Command* cmd = Commands::instance()->byId(CommandId::MoveMask());
    cmd->loadParams(p);
    EXPECT_FALSE(cmd->isEnabled(ctx));
  }

  // 2. Headless MoveMask(wrap=true) with delta=(0,0) (activeView()==nullptr) must be a zero-undo
  //    no-op and must not corrupt the tilemap even when mixed {norm, tm} is selected
  {
    view::RealRange range;
    SelectedLayers selLayers;
    selLayers.insert(norm);
    selLayers.insert(tm);
    SelectedFrames selFrames;
    selFrames.insert(frame_t(0));
    range.setSelectedLayers(selLayers);
    range.setSelectedFrames(selFrames);
    range.setType(view::Range::kCels);
    ctx->setActiveLayer(norm);
    ctx->setRange(range);
    ctx->updateFlags();

    const auto* undoBefore = doc->undoHistory()->currentState();
    Params p;
    p.set("target", "content");
    p.set("direction", "right");
    p.set("units", "pixel");
    p.set("quantity", "4");
    p.set("wrap", "true");
    Command* cmd = Commands::instance()->byId(CommandId::MoveMask());
    cmd->loadParams(p);
    EXPECT_TRUE(cmd->isEnabled(ctx));
    ctx->executeCommand(cmd, p);

    EXPECT_EQ(undoBefore, doc->undoHistory()->currentState());
    EXPECT_EQ(gfx::Size(2, 2), tm->cel(frame_t(0))->image()->size());
    EXPECT_EQ(1u, get_pixel(tm->cel(frame_t(0))->image(), 0, 0));
    EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(norm->cel(frame_t(0))->image(), 2, 2));
  }

  close_doc_quietly(ctx, doc);
}

TEST(MultiCelCommands, RotateNonOrthogonalAngleMixedAndWholeSpriteNoSpuriousUndo)
{
  auto srcDoc = make_solid_source_doc(8, 8, rgba(255, 0, 0, 255));

  Context* ctx = App::instance()->context();
  Doc* doc = create_host_doc(ctx, 32, 32, 1);
  ASSERT_NE(nullptr, doc);
  Sprite* spr = doc->sprite();

  auto* norm = static_cast<LayerImage*>(spr->root()->firstLayer());
  ImageRef normImg(Image::create(IMAGE_RGB, 8, 8));
  clear_image(normImg.get(), rgba(0, 255, 0, 255));
  norm->cel(frame_t(0))->data()->setImage(normImg, norm);

  auto* so = new LayerSmartObject(spr, "");
  spr->root()->addLayer(so);
  so->setLinkedDoc(srcDoc.get());
  so->setSourceSize(gfx::Size(8, 8));
  so->syncPropertiesToUserData();
  so->renderAllCels();

  // 1. Mixed {norm, so} Rotate(target="mask", angle=45) must reject cleanly with 0 undo steps
  {
    view::RealRange range;
    SelectedLayers selLayers;
    selLayers.insert(norm);
    selLayers.insert(so);
    SelectedFrames selFrames;
    selFrames.insert(frame_t(0));
    range.setSelectedLayers(selLayers);
    range.setSelectedFrames(selFrames);
    range.setType(view::Range::kCels);
    ctx->setActiveLayer(norm);
    ctx->setRange(range);
    ctx->updateFlags();

    const auto* undoBefore = doc->undoHistory()->currentState();
    Params p;
    p.set("target", "mask");
    p.set("angle", "45");
    p.set("ui", "false");
    ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), p);

    EXPECT_EQ(undoBefore, doc->undoHistory()->currentState());
    EXPECT_DOUBLE_EQ(0.0, so->transformForFrame(frame_t(0)).angle);
    EXPECT_EQ(gfx::Size(8, 8), norm->cel(frame_t(0))->image()->size());
  }

  // 2. Whole-sprite Rotate(angle=45) must reject cleanly with 0 undo steps
  {
    ctx->setRange(view::RealRange());
    const auto* undoBefore = doc->undoHistory()->currentState();
    Params p;
    p.set("angle", "45");
    p.set("ui", "false");
    ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), p);

    EXPECT_EQ(undoBefore, doc->undoHistory()->currentState());
    EXPECT_DOUBLE_EQ(0.0, so->angle());
    EXPECT_EQ(gfx::Size(32, 32), spr->size());
  }

  // 3. SO-only Rotate(target="mask", angle=45) still succeeds cleanly
  {
    view::RealRange range;
    range.startRange(so, frame_t(0), view::Range::kCels);
    range.endRange(so, frame_t(0));
    ctx->setActiveLayer(so);
    ctx->setRange(range);

    Params p;
    p.set("target", "mask");
    p.set("angle", "45");
    p.set("ui", "false");
    ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), p);
    EXPECT_DOUBLE_EQ(45.0, so->transformForFrame(frame_t(0)).angle);
  }

  close_doc_quietly(ctx, doc);
}

TEST(MultiCelCommands, RotateAndFlipEmptySmartObjectCelsNoResurrection)
{
  auto srcDoc = make_solid_source_doc(4, 6, rgba(255, 0, 0, 255));

  Context* ctx = App::instance()->context();
  Doc* doc = create_host_doc(ctx, 24, 24, 2);
  ASSERT_NE(nullptr, doc);
  Sprite* spr = doc->sprite();

  auto* so = new LayerSmartObject(spr, "");
  spr->root()->addLayer(so);
  so->setLinkedDoc(srcDoc.get());
  so->setSourceSize(gfx::Size(4, 6));
  so->syncPropertiesToUserData();
  so->renderAllCels();
  ASSERT_EQ(2, so->cels().size());

  // Clear all cels on SO
  {
    ContextWriter writer(ctx);
    Tx tx(writer, "Clear all SO cels");
    DocApi api = doc->getApi(tx);
    api.clearCel(so, frame_t(0));
    api.clearCel(so, frame_t(1));
    tx.commit();
  }
  ASSERT_TRUE(so->cels().empty());

  view::RealRange range;
  range.startRange(so, frame_t(0), view::Range::kCels);
  range.endRange(so, frame_t(1));
  ctx->setActiveLayer(so);
  ctx->setRange(range);

  Params rotMask;
  rotMask.set("target", "mask");
  rotMask.set("angle", "90");
  rotMask.set("ui", "false");
  ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), rotMask);
  EXPECT_TRUE(so->cels().empty());

  Params flipMask;
  flipMask.set("target", "mask");
  flipMask.set("orientation", "horizontal");
  ctx->executeCommand(Commands::instance()->byId(CommandId::Flip()), flipMask);
  EXPECT_TRUE(so->cels().empty());

  ctx->setRange(view::RealRange());
  Params rotSprite;
  rotSprite.set("angle", "90");
  rotSprite.set("ui", "false");
  ctx->executeCommand(Commands::instance()->byId(CommandId::Rotate()), rotSprite);
  EXPECT_TRUE(so->cels().empty());

  Params flipSprite;
  flipSprite.set("orientation", "vertical");
  ctx->executeCommand(Commands::instance()->byId(CommandId::Flip()), flipSprite);
  EXPECT_TRUE(so->cels().empty());

  close_doc_quietly(ctx, doc);
}
