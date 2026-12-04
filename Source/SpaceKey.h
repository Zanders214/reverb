#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

/**
    SpaceKey: one key naming the space in use (ROOM, HALL, PLATE, CHAMBER).

    A click steps to the next space (CHAMBER wraps round to ROOM), a
    shift-click to the one before, and a right-click (or ctrl-click) opens a
    menu of all four to jump straight to one.
*/
class SpaceKey final : public juce::TextButton
{
public:
    /** +1 for the next space, -1 for the one before. */
    std::function<void (int step)> onStep;
    /** Right-click: show every space to choose from. */
    std::function<void()> onMenu;

private:
    void clicked (const juce::ModifierKeys& mods) override
    {
        if (mods.isPopupMenu())
        {
            if (onMenu != nullptr)
                onMenu();
        }
        else if (onStep != nullptr)
        {
            onStep (mods.isShiftDown() ? -1 : 1);
        }
    }
};
