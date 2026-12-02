// Aseprite
// Copyright (C) 2026  Igara Studio S.A.
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#define TEST_APP
#include "tests/app_test.h"

#include "app/cmd/set_user_data.h"
#include "app/context.h"
#include "app/doc.h"
#include "app/doc_api.h"
#include "app/doc_undo.h"
#include "app/test_context.h"
#include "app/tx.h"
#include "doc/cel.h"
#include "doc/document.h"
#include "doc/image.h"
#include "doc/layer.h"
#include "doc/layer_smart_object.h"
#include "doc/primitives.h"
#include "doc/sprite.h"

#include <memory>

using namespace app;
using namespace doc;

TEST(MultiCelMove, SingleTxNormalAndSmartObjectUndoRedo)
{
  auto srcDoc = std::make_unique<Document>();
  auto* srcSpr = new Sprite(ImageSpec(ColorMode::RGB, 4, 4), 256);
  srcDoc->sprites().add(srcSpr);
  auto* srcLayer = new LayerImage(srcSpr);
  srcSpr->root()->addLayer(srcLayer);
  ImageRef srcImg(Image::create(IMAGE_RGB, 4, 4));
  clear_image(srcImg.get(), rgba(255, 0, 0, 255));
  srcLayer->addCel(new Cel(frame_t(0), srcImg));

  TestContextT<Context> ctx;
  std::unique_ptr<Doc> doc(ctx.documents().add(24, 24));
  Sprite* spr = doc->sprite();
  spr->setTotalFrames(frame_t(4));

  auto* normLayer = static_cast<LayerImage*>(spr->root()->firstLayer());
  ImageRef normImg(Image::create(IMAGE_RGB, 4, 4));
  clear_image(normImg.get(), rgba(0, 255, 0, 255));
  Cel* normCel0 = normLayer->cel(frame_t(0));
  ASSERT_NE(nullptr, normCel0);
  normCel0->data()->setImage(normImg, normLayer);
  normCel0->setPosition(1, 2);
  normLayer->addCel(Cel::MakeLink(frame_t(1), normCel0));

  auto* smart = new LayerSmartObject(spr, "");
  spr->root()->addLayer(smart);
  smart->setLinkedDoc(srcDoc.get());
  smart->setSourceSize(gfx::Size(4, 4));
  smart->syncPropertiesToUserData();
  smart->renderAllCels();

  ASSERT_EQ(4, smart->cels().size());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(0))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(2))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(3))->position());

  {
    ContextWriter writer(&ctx);
    Tx tx(writer, "Move Cels", ModifyDocument);
    DocApi api = doc->getApi(tx);

    api.setCelPosition(spr, normCel0, normCel0->x() + 5, normCel0->y() + 3);

    auto data = smart->userData();
    for (frame_t f : { frame_t(1), frame_t(2) }) {
      auto tr = smart->transformForFrame(f);
      tr.position.x = LayerSmartObject::snap_affine(tr.position.x + 5);
      tr.position.y = LayerSmartObject::snap_affine(tr.position.y + 3);
      smart->writeFrameTransform(data, f, tr);
    }
    tx(new cmd::SetUserData(smart, data, doc.get()));
    tx.commit();
  }

  EXPECT_EQ(gfx::Point(6, 5), normLayer->cel(frame_t(0))->position());
  EXPECT_EQ(gfx::Point(6, 5), normLayer->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(0))->position());
  EXPECT_EQ(gfx::Point(5, 3), smart->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Point(5, 3), smart->cel(frame_t(2))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(3))->position());

  // 1-step Undo reverts both normal and Smart Object cels atomically
  ASSERT_TRUE(doc->undoHistory()->canUndo());
  doc->undoHistory()->undo();
  EXPECT_EQ(gfx::Point(1, 2), normLayer->cel(frame_t(0))->position());
  EXPECT_EQ(gfx::Point(1, 2), normLayer->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(2))->position());
  EXPECT_TRUE(LayerSmartObject::frameTransforms(smart->userData()).empty());

  // 1-step Redo restores both atomically
  ASSERT_TRUE(doc->undoHistory()->canRedo());
  doc->undoHistory()->redo();
  EXPECT_EQ(gfx::Point(6, 5), normLayer->cel(frame_t(0))->position());
  EXPECT_EQ(gfx::Point(5, 3), smart->cel(frame_t(1))->position());
  EXPECT_EQ(gfx::Point(5, 3), smart->cel(frame_t(2))->position());
  EXPECT_EQ(gfx::Point(0, 0), smart->cel(frame_t(3))->position());

  doc->close();
}
