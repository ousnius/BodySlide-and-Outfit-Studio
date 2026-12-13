/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "UndoHistory.h"
#include "UndoState.h"

#include <algorithm>
#include <utility>

void UndoStateShape::SetTransferBaseline(std::vector<nifly::Vector3> before) {
    transferVertexCount = before.size();
    transferBefore = {};
    sparseTransferBefore.clear();
    // New morphs need no snapshot. For sparse replacements, retain only the
    // nonzero prior values among touched vertices, in vertex order.
    size_t sparseCount = 0;
    for (const auto& entry : restDiffs) {
        const int vertex = entry.first;
        if (vertex >= 0 && static_cast<size_t>(vertex) < before.size() && !before[vertex].IsZero())
            ++sparseCount;
    }
    if (sparseCount * sizeof(TargetDataDiff) < before.size() * sizeof(nifly::Vector3)) {
        sparseTransferBefore.reserve(sparseCount);
        for (const auto& entry : restDiffs) {
            const int vertex = entry.first;
            if (vertex >= 0 && static_cast<size_t>(vertex) < before.size() && !before[vertex].IsZero())
                sparseTransferBefore.push_back({static_cast<uint16_t>(vertex), before[vertex]});
        }
        std::sort(sparseTransferBefore.begin(), sparseTransferBefore.end(),
                  [](const auto& a, const auto& b) { return a.index < b.index; });
    }
    else if (std::any_of(before.begin(), before.end(), [](const auto& v) { return !v.IsZero(); }))
        transferBefore = std::move(before);
}

nifly::Vector3 UndoStateShape::TransferValueBefore(int vertex) const {
    if (!transferBefore.empty())
        return transferBefore[vertex];
    const auto it = std::lower_bound(sparseTransferBefore.begin(), sparseTransferBefore.end(), vertex,
                                     [](const auto& entry, int index) { return entry.index < index; });
    return it != sparseTransferBefore.end() && it->index == vertex ? it->diff : nifly::Vector3();
}

void UndoHistory::ClearHistory() {
	states.clear();
	curIndex = UH_NONE;
}

void UndoHistory::DiscardStep(bool undo) {
	if (undo ? !CanUndo() : !CanRedo())
		return;
	const uint32_t index = undo ? curIndex : curIndex + 1;
	states.erase(states.begin() + index);
	if (undo)
		--curIndex;
}

void UndoHistory::RenameTransferShape(const std::string& oldName, const std::string& newName) {
	for (auto& state : states)
		for (auto& shape : state->usss)
			if (shape.transferVertexCount && shape.shapeName == oldName)
				shape.shapeName = newName;
}

void UndoHistory::RenameTransferSlider(const std::string& oldName, const std::string& newName) {
	for (auto& state : states)
		if (state->sliderName == oldName && !state->usss.empty() && state->usss.front().transferVertexCount)
			state->sliderName = newName;
}

bool UndoHistory::PopState() {
	if (states.empty())
		return false;

	if (curIndex + 1 == states.size())
		curIndex--;

	states.pop_back();
	return true;
}

UndoStateProject* UndoHistory::PushState(std::unique_ptr<UndoStateProject> uspp) {
	size_t nStrokes = states.size();
	if (curIndex + 1 < nStrokes)
		states.resize(curIndex + 1);
	else if (nStrokes == UH_MAX_UNDO)
		states.erase(states.begin());
	states.push_back(std::move(uspp));
	curIndex = static_cast<uint32_t>(states.size() - 1);
	return states.back().get();
}

bool UndoHistory::BackStepHistory() {
	if (curIndex != UH_NONE) {
		curIndex--;
		return true;
	}
	return false;
}

bool UndoHistory::ForwardStepHistory() {
	if (states.empty())
		return false;

	size_t nStrokes = states.size();
	if (curIndex == UH_NONE || curIndex < nStrokes - 1) {
		++curIndex;
		return true;
	}
	return false;
}
