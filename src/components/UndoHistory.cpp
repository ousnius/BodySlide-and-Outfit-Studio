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
    transferBefore.clear();
    sparseTransferBefore.clear();
    // Beyond 25% occupancy, keep the input buffer and avoid sorting and
    // repeated binary searches. Empty morphs need no baseline allocation.
    const size_t limit = before.size() / 4;
    const bool allTouched = restDiffs.size() == before.size();
    size_t count = 0;
    auto visit = [&](auto retain) {
        if (allTouched) {
            for (size_t i = 0; i < before.size(); ++i)
                if (!before[i].IsZero() && !retain(i))
                    return;
        }
        else {
            for (const auto& entry : restDiffs) {
                const size_t i = static_cast<size_t>(entry.first);
                if (i < before.size() && !before[i].IsZero() && !retain(i))
                    return;
            }
        }
    };
    visit([&](size_t) { return ++count <= limit; });
    if (!count)
        return;
    if (count > limit) {
        transferBefore = std::move(before);
        return;
    }
    sparseTransferBefore.reserve(count);
    visit([&](size_t i) {
        sparseTransferBefore.push_back({static_cast<uint16_t>(i), before[i]});
        return true;
    });
    if (!allTouched)
        std::sort(sparseTransferBefore.begin(), sparseTransferBefore.end(),
                  [](const auto& a, const auto& b) { return a.index < b.index; });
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
