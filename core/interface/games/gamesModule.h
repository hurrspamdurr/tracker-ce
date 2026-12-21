#pragma once

#include "core/modulesBase.h"

class cGamesModule : public ModuleBase
{
  public:
    void update() override;
    void start(uint32_t options) override;
    void stop() override;
    void initDisplayControls() override;
    void destroyDisplayControls() override {}

    bool ownsDisplay() const { return active_; }

  private:
    bool active_ = false;
};

extern cGamesModule gamesModule;
bool gamesOwnsDisplay();
