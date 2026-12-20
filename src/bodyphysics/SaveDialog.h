/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ActorScene.h"

#include <string>
#include <vector>

#include <wx/wx.h>

// Asks where a save goes, every time: over the files it read (in the mod they came from), or into Mod Organizer's
// overwrite folder, where the edited files win and the originals stay as their authors made them. With a CBPC preset
// folder loaded, it also offers the two AIO files. False if the user cancelled.
bool AskSaveTarget(wxWindow* parent,
				   const wxString& title,
				   const std::vector<BodyPhysics::SaveFile>& files,
				   const std::string& overwriteFolder,
				   BodyPhysics::SaveTarget& target,
				   bool* aio = nullptr);
