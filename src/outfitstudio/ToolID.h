/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once


// The editing tools of the viewport
enum class ToolID {
	Any = -1,
	Select = 0,
	MaskBrush,
	InflateBrush,
	DeflateBrush,
	MoveBrush,
	SmoothBrush,
	UndiffBrush,
	WeightBrush,
	ColorBrush,
	AlphaBrush,
	CollapseVertex,
	FlipEdge,
	SplitEdge,
	MoveVertex,
	Transform,
	Pivot,
    VertexEdit,
    OriginRadius
};
