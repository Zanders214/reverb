#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Zanders/ZandersLookAndFeel.h"

/**
    Reverb draws with the shared Zanders rack look as it is: its keys, the
    DECAY dial (see Zanders::LookAndFeel::setDial), faders, menus and text
    fields all come from Zanders::LookAndFeel.
*/
using ReverbLookAndFeel = Zanders::LookAndFeel;
