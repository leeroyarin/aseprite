// Aseprite View Library
// Copyright (c) 2026 Igara Studio S.A.
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include <gtest/gtest.h>

#include "doc/cel.h"
#include "doc/document.h"
#include "doc/image.h"
#include "doc/layer.h"
#include "doc/layer_smart_object.h"
#include "doc/layer_tilemap.h"
#include "doc/sprite.h"
#include "doc/tileset.h"
#include "doc/tilesets.h"
#include "view/cels.h"
#include "view/range.h"

#include <algorithm>
#include <memory>

using namespace doc;
using namespace view;

TEST(Cels, MoveCelSkipsHiddenAndLockedHierarchy)
{
  auto doc = std::make_shared<Document>();
  auto* spr = new Sprite(ImageSpec(ColorMode::RGB, 8, 8), 256);
  doc->sprites().add(spr);

  auto* visibleLayer = new LayerImage(spr);
  visibleLayer->setName("Visible");
  visibleLayer->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));
  spr->root()->addLayer(visibleLayer);

  auto* hiddenLayer = new LayerImage(spr);
  hiddenLayer->setName("Hidden");
  hiddenLayer->setVisible(false);
  hiddenLayer->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));
  spr->root()->addLayer(hiddenLayer);

  auto* lockedLayer = new LayerImage(spr);
  lockedLayer->setName("Locked");
  lockedLayer->setEditable(false);
  lockedLayer->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));
  spr->root()->addLayer(lockedLayer);

  auto* hiddenGroup = new LayerGroup(spr);
  hiddenGroup->setName("HiddenGroup");
  hiddenGroup->setVisible(false);
  spr->root()->addLayer(hiddenGroup);

  auto* hiddenGroupChild = new LayerImage(spr);
  hiddenGroupChild->setName("HiddenGroupChild");
  hiddenGroupChild->setVisible(true);
  hiddenGroupChild->setEditable(true);
  hiddenGroupChild->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));
  hiddenGroup->addLayer(hiddenGroupChild);

  auto* lockedGroup = new LayerGroup(spr);
  lockedGroup->setName("LockedGroup");
  lockedGroup->setEditable(false);
  spr->root()->addLayer(lockedGroup);

  auto* lockedGroupChild = new LayerImage(spr);
  lockedGroupChild->setName("LockedGroupChild");
  lockedGroupChild->setVisible(true);
  lockedGroupChild->setEditable(true);
  lockedGroupChild->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));
  lockedGroup->addLayer(lockedGroupChild);

  Range range;
  SelectedLayers selLayers;
  selLayers.insert(visibleLayer);
  selLayers.insert(hiddenLayer);
  selLayers.insert(lockedLayer);
  selLayers.insert(hiddenGroupChild);
  selLayers.insert(lockedGroupChild);
  SelectedFrames selFrames;
  selFrames.insert(frame_t(0));
  range.setSelectedLayers(selLayers);
  range.setSelectedFrames(selFrames);
  range.setType(Range::kCels);

  CelList cels = get_unique_cels_to_move_cel(spr, range);
  ASSERT_EQ(1, cels.size());
  EXPECT_EQ(visibleLayer, cels[0]->layer());
}

TEST(Cels, MoveCelDeduplicatesNormalLinkedCels)
{
  auto doc = std::make_shared<Document>();
  auto* spr = new Sprite(ImageSpec(ColorMode::RGB, 8, 8), 256);
  spr->setTotalFrames(frame_t(3));
  doc->sprites().add(spr);

  auto* layer = new LayerImage(spr);
  spr->root()->addLayer(layer);

  auto* cel0 = new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2)));
  layer->addCel(cel0);
  layer->addCel(Cel::MakeLink(frame_t(1), cel0));
  auto* cel2 = new Cel(frame_t(2), ImageRef(Image::create(IMAGE_RGB, 2, 2)));
  layer->addCel(cel2);

  Range range;
  range.startRange(layer, frame_t(0), Range::kCels);
  range.endRange(layer, frame_t(2));

  CelList cels = get_unique_cels_to_move_cel(spr, range);
  ASSERT_EQ(2, cels.size());
  EXPECT_EQ(cel0->data()->id(), cels[0]->data()->id());
  EXPECT_EQ(cel2->data()->id(), cels[1]->data()->id());
}

TEST(Cels, RangeKindsConvertToCels)
{
  auto doc = std::make_shared<Document>();
  auto* spr = new Sprite(ImageSpec(ColorMode::RGB, 8, 8), 256);
  spr->setTotalFrames(frame_t(3));
  doc->sprites().add(spr);

  auto* layer1 = new LayerImage(spr);
  auto* layer2 = new LayerImage(spr);
  spr->root()->addLayer(layer1);
  spr->root()->addLayer(layer2);

  for (frame_t f = 0; f < 3; ++f) {
    layer1->addCel(new Cel(f, ImageRef(Image::create(IMAGE_RGB, 2, 2))));
    layer2->addCel(new Cel(f, ImageRef(Image::create(IMAGE_RGB, 2, 2))));
  }

  // Range::kLayers with empty selectedFrames()
  {
    Range range;
    SelectedLayers selLayers;
    selLayers.insert(layer1);
    selLayers.insert(layer2);
    range.setSelectedLayers(selLayers);
    ASSERT_TRUE(range.selectedFrames().empty());
    ASSERT_TRUE(range.convertToCels(spr));
    EXPECT_EQ(Range::kCels, range.type());
    EXPECT_EQ(3, range.frames());
    EXPECT_EQ(6, get_cels(spr, range).size());
  }

  // Range::kFrames with empty selectedLayers()
  {
    Range range;
    SelectedFrames selFrames;
    selFrames.insert(frame_t(1));
    selFrames.insert(frame_t(2));
    range.setSelectedFrames(selFrames);
    ASSERT_TRUE(range.selectedLayers().empty());
    ASSERT_TRUE(range.convertToCels(spr));
    EXPECT_EQ(Range::kCels, range.type());
    EXPECT_EQ(2, range.layers());
    EXPECT_EQ(4, get_cels(spr, range).size());
  }

  // Range::kCels explicit subset
  {
    Range range;
    range.startRange(layer1, frame_t(0), Range::kCels);
    range.endRange(layer1, frame_t(1));
    ASSERT_TRUE(range.convertToCels(spr));
    CelList cels = get_cels(spr, range);
    ASSERT_EQ(2, cels.size());
    EXPECT_TRUE(std::all_of(cels.begin(), cels.end(), [&](Cel* c) {
      return c->layer() == layer1;
    }));
  }
}

TEST(Cels, EditPixelsSkipsSmartObjectReferenceLockedHiddenAndDeduplicatesLinks)
{
  auto doc = std::make_shared<Document>();
  auto* spr = new Sprite(ImageSpec(ColorMode::RGB, 8, 8), 256);
  spr->setTotalFrames(frame_t(2));
  doc->sprites().add(spr);

  auto* norm = new LayerImage(spr);
  norm->setName("Norm");
  spr->root()->addLayer(norm);
  auto* normCel0 = new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2)));
  norm->addCel(normCel0);
  norm->addCel(Cel::MakeLink(frame_t(1), normCel0));

  auto* smart = new LayerSmartObject(spr, "");
  smart->setName("SO");
  spr->root()->addLayer(smart);
  smart->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));

  auto* ref = new LayerImage(spr);
  ref->setName("Ref");
  ref->setReference(true);
  spr->root()->addLayer(ref);
  ref->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));

  const tileset_index tsi = spr->tilesets()->add(new Tileset(spr, Grid(gfx::Size(4, 4)), 2));
  auto* tm = new LayerTilemap(spr, tsi);
  tm->setName("TM");
  spr->root()->addLayer(tm);
  tm->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_TILEMAP, 2, 2))));

  auto* lockedGrp = new LayerGroup(spr);
  lockedGrp->setEditable(false);
  spr->root()->addLayer(lockedGrp);
  auto* lockedChild = new LayerImage(spr);
  lockedGrp->addLayer(lockedChild);
  lockedChild->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));

  auto* hiddenGrp = new LayerGroup(spr);
  hiddenGrp->setVisible(false);
  spr->root()->addLayer(hiddenGrp);
  auto* hiddenChild = new LayerImage(spr);
  hiddenGrp->addLayer(hiddenChild);
  hiddenChild->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));

  Range range;
  SelectedLayers selLayers;
  selLayers.insert(norm);
  selLayers.insert(smart);
  selLayers.insert(ref);
  selLayers.insert(tm);
  selLayers.insert(lockedChild);
  selLayers.insert(hiddenChild);
  SelectedFrames selFrames;
  selFrames.insert(frame_t(0));
  selFrames.insert(frame_t(1));
  range.setSelectedLayers(selLayers);
  range.setSelectedFrames(selFrames);
  range.setType(Range::kCels);

  CelList cels = get_unique_cels_to_edit_pixels(spr, range);
  ASSERT_EQ(2, cels.size());
  auto hasLayer = [&](const Layer* target) {
    return std::any_of(cels.begin(), cels.end(), [&](const Cel* c) {
      return c->layer() == target;
    });
  };
  EXPECT_TRUE(hasLayer(norm));
  EXPECT_TRUE(hasLayer(tm));
}

TEST(Cels, MoveCelIncludesSmartObjectAndReferenceSkipsHiddenLocked)
{
  auto doc = std::make_shared<Document>();
  auto* spr = new Sprite(ImageSpec(ColorMode::RGB, 8, 8), 256);
  doc->sprites().add(spr);

  auto* smart = new LayerSmartObject(spr, "");
  spr->root()->addLayer(smart);
  smart->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));

  auto* ref = new LayerImage(spr);
  ref->setReference(true);
  spr->root()->addLayer(ref);
  ref->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));

  const tileset_index tsi = spr->tilesets()->add(new Tileset(spr, Grid(gfx::Size(4, 4)), 2));
  auto* tm = new LayerTilemap(spr, tsi);
  spr->root()->addLayer(tm);
  tm->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_TILEMAP, 2, 2))));

  auto* hiddenSmart = new LayerSmartObject(spr, "");
  hiddenSmart->setVisible(false);
  spr->root()->addLayer(hiddenSmart);
  hiddenSmart->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));

  auto* lockedRef = new LayerImage(spr);
  lockedRef->setReference(true);
  lockedRef->setEditable(false);
  spr->root()->addLayer(lockedRef);
  lockedRef->addCel(new Cel(frame_t(0), ImageRef(Image::create(IMAGE_RGB, 2, 2))));

  Range range;
  SelectedLayers selLayers;
  selLayers.insert(smart);
  selLayers.insert(ref);
  selLayers.insert(tm);
  selLayers.insert(hiddenSmart);
  selLayers.insert(lockedRef);
  SelectedFrames selFrames;
  selFrames.insert(frame_t(0));
  range.setSelectedLayers(selLayers);
  range.setSelectedFrames(selFrames);
  range.setType(Range::kCels);

  CelList cels = get_unique_cels_to_move_cel(spr, range);
  ASSERT_EQ(3, cels.size());
  auto hasLayer = [&](const Layer* target) {
    return std::any_of(cels.begin(), cels.end(), [&](const Cel* c) {
      return c->layer() == target;
    });
  };
  EXPECT_TRUE(hasLayer(smart));
  EXPECT_TRUE(hasLayer(ref));
  EXPECT_TRUE(hasLayer(tm));
}

int main(int argc, char** argv)
{
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
