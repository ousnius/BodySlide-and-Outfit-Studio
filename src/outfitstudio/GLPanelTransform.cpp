/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

// Viewport: the transform tool, the pivot and the rotation center

#include "GLPanel.h"
#include "PosePanel.h"
#include "OutfitStudioFrame.h"
#include "AnimationPlayer.h"
#include "PhysicsPreview.h"
#include "components/TweakBrush.h"
#include "components/Mesh.h"

#include <cmath>
#include <cstdlib>
#include <iterator>
#include <sstream>
#include <algorithm>
#include <limits>

using namespace nifly;

void wxGLPanel::UpdateOriginFrames() {
    if (isTransforming)
        return;
    gizmoFrame = {};
    anchorFrames.clear();
    const auto& anchors = pivotAnchorCaptureActive ? pendingPivotAnchors : attachedPivotAnchors;
    if ((!normalOrientation && !showOriginAxes) || nodesMode || bonesMode || anchors.empty())
        return;
    // Visit each source shape once, even when several anchors share the mesh.
    std::unordered_map<Mesh*, std::unordered_map<int, size_t>> vertices;
    std::vector<Vector3> normals(anchors.size());
    for (size_t i = 0; i < anchors.size(); ++i) {
        const auto& anchor = anchors[i];
        Mesh* mesh = gls.GetMesh(anchor.shapeName);
        if (mesh && anchor.vertexIndex >= 0 && anchor.vertexIndex < mesh->nVerts)
            vertices[mesh][anchor.vertexIndex] = i;
    }
    for (const auto& [mesh, indices] : vertices) {
        for (int i = 0; i < mesh->nTris; ++i) {
            const auto& tri = mesh->tris[i];
            for (int vertex : {tri.p1, tri.p2, tri.p3}) {
                auto found = indices.find(vertex);
                if (found != indices.end())
                    normals[found->second] += tri.trinormal(mesh->verts.get());
            }
        }
        for (const auto& entry : indices) {
            auto& normal = normals[entry.second];
            normal = mesh->TransformDirMeshToModel(normal);
        }
    }
    Vector3 sum;
    for (const auto& normal : normals) {
        anchorFrames.push_back(FrameFromNormal(normal));
        if (normal.length() > EPSILON)
            sum += anchorFrames.back().z;
    }
    if (normalOrientation) {
        size_t active = selectedPivotAnchorIndex >= 0 ? selectedPivotAnchorIndex : 0;
        if (individualOrigins && (active >= anchors.size() || anchors[active].radius <= EPSILON)) {
            active = 0;
            while (active < anchors.size() && anchors[active].radius <= EPSILON)
                ++active;
            if (active == anchors.size())
                return;
        }
        gizmoFrame = individualOrigins || sum.length() <= EPSILON
            ? anchorFrames.at(active < anchors.size() ? active : 0) : FrameFromNormal(sum);
    }
}

bool wxGLPanel::StartTransform(const wxPoint& screenPos) {
	TweakPickInfo tpi;
	Mesh* hitMesh;
	bool hit = gls.CollideOverlay(screenPos.x, screenPos.y, tpi.origin, tpi.normal, &hitMesh);
	if (!hit)
		return false;

	if (!os->CheckEditableState())
		return false;

	tpi.center = xformCenter;
	xformCenterInitial = xformCenter;

	std::string mname = hitMesh->shapeName;
    const bool aligned = normalOrientation && !nodesMode && !bonesMode && !attachedPivotAnchors.empty();
    translateBrush.SetFrame(gizmoFrame, aligned);
    if (aligned) {
        const bool uniform = mname == "ScaleUniformMesh";
        const int type = uniform ? 3 : mname.find("Rotate") != std::string::npos ? 1 :
            mname.find("Scale") != std::string::npos ? 2 : mname.find("Move") != std::string::npos ? 0 : -1;
        if (type < 0 || (!uniform && mname[0] != 'X' && mname[0] != 'Y' && mname[0] != 'Z'))
            return false;
        translateBrush.SetXFormType(type);
        tpi.view = Vector3(mname[0] == 'X', mname[0] == 'Y', mname[0] == 'Z');
        Vector3 ray, nearPoint;
        gls.GetPickRay(screenPos.x, screenPos.y, nullptr, ray, nearPoint);
        const Vector3 axis = gizmoFrame.ToModel(tpi.view);
        tpi.normal = uniform ? ray : type == 1 ? axis : ray - axis * ray.dot(axis);
        if (tpi.normal.length() <= EPSILON)
            return false;
        tpi.normal /= tpi.normal.length();
        if (!gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, tpi.normal, tpi.center.dot(tpi.normal)))
            return false;
        if (uniform) {
            Vector3 above;
            if (!gls.CollidePlane(screenPos.x, screenPos.y - 1, above, tpi.normal, tpi.center.dot(tpi.normal)))
                return false;
            tpi.view = above - tpi.origin;
            tpi.view.Normalize();
        }
    }
    else if (mname.find("Move") != std::string::npos) {
		translateBrush.SetXFormType(0);
		switch (mname[0]) {
			case 'X':
				tpi.view = Vector3(1.0f, 0.0f, 0.0f);
				tpi.normal = Vector3(0.0f, 0.0f, 1.0f);
				break;
			case 'Y':
				tpi.view = Vector3(0.0f, 1.0f, 0.0f);
				tpi.normal = Vector3(0.0f, 0.0f, 1.0f);
				break;
			case 'Z':
				tpi.view = Vector3(0.0f, 0.0f, 1.0f);
				tpi.normal = Vector3(1.0f, 0.0f, 0.0f);
				break;
		}
	}
	else if (mname.find("Rotate") != std::string::npos) {
		translateBrush.SetXFormType(1);
		switch (mname[0]) {
			case 'X':
				gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, Vector3(1.0f, 0.0f, 0.0f), tpi.center.x);
				//tpi.view = Vector3(0.0f, 1.0f, 0.0f);
				tpi.normal = Vector3(1.0f, 0.0f, 0.0f);
				break;
			case 'Y':
				gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, Vector3(0.0f, 1.0f, 0.0f), tpi.center.y);
				//tpi.view = Vector3(-1.0f, 0.0f, 0.0f);
				tpi.normal = Vector3(0.0f, 1.0f, 0.0f);
				break;
			case 'Z':
				gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, Vector3(0.0f, 0.0f, 1.0f), tpi.center.z);
				//tpi.view = Vector3(-1.0f, 0.0f, 0.0f);
				tpi.normal = Vector3(0.0f, 0.0f, 1.0f);
				break;
		}
	}
	else if (mname.find("Scale") != std::string::npos) {
		if (mname.find("Uniform") == std::string::npos) {
			translateBrush.SetXFormType(2);
			switch (mname[0]) {
				case 'X':
					tpi.view = Vector3(1.0f, 0.0f, 0.0f);
					tpi.normal = Vector3(0.0f, 0.0f, 1.0f);
					break;
				case 'Y':
					tpi.view = Vector3(0.0f, 1.0f, 0.0f);
					tpi.normal = Vector3(0.0f, 0.0f, 1.0f);
					break;
				case 'Z':
					tpi.view = Vector3(0.0f, 0.0f, 1.0f);
					tpi.normal = Vector3(1.0f, 0.0f, 0.0f);
					break;
			}
		}
		else {
			translateBrush.SetXFormType(3);
			gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, Vector3(1.0f, 0.0f, 0.0f), tpi.center.x);
			gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, Vector3(0.0f, 1.0f, 0.0f), tpi.center.y);
			gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, Vector3(0.0f, 0.0f, 1.0f), tpi.center.z);
			tpi.normal = Vector3(0.0f, 0.0f, 1.0f);
		}
	}
	else
		return false;

    translateBrush.setMirror(!nodesMode && !bonesMode && gizmoXMirror);

	if (!nodesMode && !bonesMode) {
        std::vector<TweakBrushInfluenceOrigin> influenceOrigins;
        influenceOrigins.reserve(attachedPivotAnchors.size());
        int selectedOrigin = -1;
        for (size_t i = 0; i < attachedPivotAnchors.size(); ++i) {
            const auto& anchor = attachedPivotAnchors[i];
            Mesh* anchorMesh = gls.GetMesh(anchor.shapeName);
            if (!anchorMesh || anchor.vertexIndex < 0 || anchor.vertexIndex >= anchorMesh->nVerts)
                continue;
            if (static_cast<int>(i) == selectedPivotAnchorIndex)
                selectedOrigin = static_cast<int>(influenceOrigins.size());
            influenceOrigins.push_back({
                anchorMesh->TransformPosMeshToModel(anchorMesh->verts[anchor.vertexIndex]),
                anchor.radius, aligned ? anchorFrames.at(i) : GizmoFrame{}
            });
        }
        translateBrush.SetMirrorPlaneX(attachedPivotAnchors.empty() ? 0.0f : xformCenter.x);
        if (!individualOrigins || attachedPivotAnchors.empty())
            translateBrush.ClearInfluenceOrigins();
        else if (!translateBrush.ConfigureIndividualOrigins(influenceOrigins, selectedOrigin)) {
            // The viewport holds mouse capture here. Avoid opening a modal dialog during a drag.
            os->statusBar->SetStatusText(_("Use Origin Radius to give at least one pivot anchor a positive radius before transforming."), 0);
            return false;
        }

		activeStroke = std::make_unique<TweakStroke>(gls.GetActiveMeshes(), &translateBrush, *os->editor.undoHistory.PushState());

		if (os->editor.bEditSlider) {
			activeStroke->usp.sliderName = os->editor.activeSlider;

			float sliderscale = os->project->SliderValue(os->editor.activeSlider);
			if (sliderscale == 0.0)
				sliderscale = 1.0;

			activeStroke->usp.sliderscale = sliderscale;
		}

		activeStroke->beginStroke(tpi);
	}
	else {
		// Bones/nodes-mode transform: edit the active bone/node directly.
		// The TweakStroke machinery isn't used here because we don't need
		// to modify any mesh vertices through a brush -- we change the
		// bone's local transform and let skinning update the meshes.
		const std::string activeBone = os->GetActiveBone();
		if (activeBone.empty())
			return false;

		// Only translate and rotate are supported for bones/nodes.
		if (mname.find("Move") != std::string::npos)
			boneXformType = 0;
		else if (mname.find("Rotate") != std::string::npos)
			boneXformType = 1;
		else
			return false;

		boneXformPickStart = tpi.origin;
		boneXformPlaneNormalModel = tpi.normal;
		boneXformAxisModel = tpi.view;
		boneXformPlaneDist = tpi.origin.dot(tpi.normal);

		// Pose mode: edit poseTranVec/poseRotVec only (no NIF writes, no
		// undo).  Only AnimBones have pose data; plain NIF nodes do not.
		boneXformPoseMode = false;
		AnimBone* poseBPtr = os->skeleton.GetBonePtr(activeBone);
		if (os->project->bPose && poseBPtr) {
			boneXformPoseMode = true;
			xformInitialLocalToParent = poseBPtr->xformToParent;
			// M = parent_pose_to_global ∘ xformToParent
			MatTransform parentPoseToGlobal;
			if (poseBPtr->parent)
				parentPoseToGlobal = poseBPtr->parent->xformPoseToGlobal;
			xformInitialParentToGlobal = parentPoseToGlobal.ComposeTransforms(poseBPtr->xformToParent);
			boneXformPoseInitialTran = poseBPtr->poseTranVec;
			boneXformPoseInitialRot = poseBPtr->poseRotVec;
		}
		else {
			// Capture the initial transforms of the active bone/node.
			xformInitialLocalToParent = MatTransform();
			xformInitialParentToGlobal = MatTransform();

			const AnimBone* bPtr = os->skeleton.GetBonePtr(activeBone);
			if (bPtr) {
				xformInitialLocalToParent = bPtr->xformToParent;
				if (bPtr->parent)
					xformInitialParentToGlobal = bPtr->parent->xformToGlobal;
			}
			else if (auto* nif = os->project->GetWorkNif()) {
				if (NiNode* node = nif->FindBlockByName<NiNode>(activeBone)) {
					xformInitialLocalToParent = node->GetTransformToParent();
					// Compose the transforms of all ancestor nodes to build
					// parent-to-global.
					NiNode* p = nif->GetParentNode(node);
					while (p) {
						xformInitialParentToGlobal = p->GetTransformToParent().ComposeTransforms(xformInitialParentToGlobal);
						p = nif->GetParentNode(p);
					}
				}
				else {
					// No AnimBone and no NiNode -- nothing to edit.
					return false;
				}
			}
			else
				return false;

			// Push an undo state.  nodeEndXformToParent is filled in in
			// EndTransform; until then it equals nodeStartXformToParent.
			UndoStateProject* usp = os->editor.undoHistory.PushState();
			usp->undoType = UndoType::NodeTransform;
			usp->boneName = activeBone;
			usp->nodeStartXformToParent = xformInitialLocalToParent;
			usp->nodeEndXformToParent = xformInitialLocalToParent;
		}
	}

	XMoveMesh->bVisible = false;
	YMoveMesh->bVisible = false;
	ZMoveMesh->bVisible = false;
	XRotateMesh->bVisible = false;
	YRotateMesh->bVisible = false;
	ZRotateMesh->bVisible = false;
	XScaleMesh->bVisible = false;
	YScaleMesh->bVisible = false;
	ZScaleMesh->bVisible = false;
	ScaleUniformMesh->bVisible = false;
	hitMesh->bVisible = true;
	return true;
}

void wxGLPanel::UpdateTransform(const wxPoint& screenPos) {
	TweakPickInfo tpi;
	Vector3 pn;
	float pd;

	if (!nodesMode && !bonesMode) {
		translateBrush.GetWorkingPlane(pn, pd);
        if (!gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, pn, pd))
            return;
		activeStroke->updateStroke(tpi);
		ShowTransformTool();
		return;
	}

	// Bones/nodes-mode transform: compute the bone/node's new local transform
	// directly from the drag and apply it.  Meshes update live via skinning.
	const std::string activeBone = os->GetActiveBone();
	if (activeBone.empty()) {
		ShowTransformTool();
		return;
	}

	// Intersect the mouse ray with the pick plane captured in StartTransform.
	gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, boneXformPlaneNormalModel, boneXformPlaneDist);

	if (boneXformPoseMode) {
		AnimBone* bPtr = os->skeleton.GetBonePtr(activeBone);
		if (!bPtr) {
			ShowTransformTool();
			return;
		}

		// M = parent_pose_to_global ∘ xformToParent  (captured in
		// xformInitialParentToGlobal).  Edits go into poseTranVec/poseRotVec
		// which are applied in the bone's own CS before xformToParent.
		if (boneXformType == 0) {
			const float t = (tpi.origin - boneXformPickStart).dot(boneXformAxisModel);
			const Vector3 axisGlobal = Mesh::TransformDirMeshToNif(boneXformAxisModel);
			const Vector3 globalOffset = axisGlobal * Mesh::TransformDistMeshToNif(t);
			const Vector3 localOffset = xformInitialParentToGlobal.InverseTransform().ApplyTransformToDiff(globalOffset);
			bPtr->poseTranVec = boneXformPoseInitialTran + localOffset;
		}
		else if (boneXformType == 1) {
			const Vector3 a = boneXformPickStart - xformCenterInitial;
			const Vector3 b = tpi.origin - xformCenterInitial;
			if (a.length() > EPSILON && b.length() > EPSILON) {
				const float sinA = a.cross(b).dot(boneXformPlaneNormalModel);
				const float cosA = a.dot(b);
				const float angle = std::atan2(sinA, cosA);

				Vector3 axisGlobal = Mesh::TransformDirMeshToNif(boneXformPlaneNormalModel);
				Vector3 axisLocal = xformInitialParentToGlobal.rotation.Transpose() * axisGlobal;
				const float axisLen = axisLocal.length();
				if (axisLen > EPSILON) {
					axisLocal /= axisLen;
					const Matrix3 rot = RotVecToMat(axisLocal * angle);
					const Matrix3 newPoseRot = rot * RotVecToMat(boneXformPoseInitialRot);
					bPtr->poseRotVec = RotMatToVec(newPoseRot);
				}
			}
		}

		bPtr->UpdatePoseTransform();

		// Live mesh update to show the pose change immediately.
		if (auto* nif = os->project->GetWorkNif()) {
            BeginAttachedPivotUpdate();
			for (auto& s : nif->GetShapes()) {
				std::vector<Vector3> verts;
				os->project->GetLiveVerts(s, verts);
				UpdateMeshVertices(s->name.get(), &verts, true, true, false);
			}
            EndAttachedPivotUpdate();
		}

		// Keep the pose-sliders GUI in sync with the new values.
		os->posePanel->PoseToGUI();

		UpdateBones();
		UpdateNodes();
		ShowTransformTool();
		return;
	}

	MatTransform newToParent = xformInitialLocalToParent;

	if (boneXformType == 0) {
		// Translate along the gizmo's axis.  Project the drag vector onto
		// the axis in model space, convert to nif distance, then map the
		// resulting global offset into parent space (so scale/rotation of
		// ancestor nodes is handled correctly).
		const float t = (tpi.origin - boneXformPickStart).dot(boneXformAxisModel);
		const Vector3 axisGlobal = Mesh::TransformDirMeshToNif(boneXformAxisModel);
		const Vector3 globalOffset = axisGlobal * Mesh::TransformDistMeshToNif(t);
		const Vector3 parentOffset = xformInitialParentToGlobal.InverseTransform().ApplyTransformToDiff(globalOffset);
		newToParent.translation = xformInitialLocalToParent.translation + parentOffset;
	}
	else if (boneXformType == 1) {
		// Rotate about the gizmo ring's axis.  Angle is the signed angle
		// between the initial and current pick vectors in the rotation plane.
		const Vector3 a = boneXformPickStart - xformCenterInitial;
		const Vector3 b = tpi.origin - xformCenterInitial;
		if (a.length() > EPSILON && b.length() > EPSILON) {
			const float sinA = a.cross(b).dot(boneXformPlaneNormalModel);
			const float cosA = a.dot(b);
			const float angle = std::atan2(sinA, cosA);

			// Convert axis from model to global, then to parent.
			Vector3 axisGlobal = Mesh::TransformDirMeshToNif(boneXformPlaneNormalModel);
			Vector3 axisParent = xformInitialParentToGlobal.rotation.Transpose() * axisGlobal;
			const float axisLen = axisParent.length();
			if (axisLen > EPSILON) {
				axisParent /= axisLen;
				const Matrix3 rot = RotVecToMat(axisParent * angle);
				newToParent.rotation = rot * xformInitialLocalToParent.rotation;
			}
		}
	}

	// Apply the new transform to the AnimBone (if any) and to the NIF node.
	// We deliberately do not recalculate xformSkinToBone: that way the mesh
	// follows the bone through skinning, the active pose updates live, and
	// the "check for bad bones" residual correctly flags the new mismatch.
	auto* nif = os->project->GetWorkNif();
	AnimBone* bPtr = os->skeleton.GetBonePtr(activeBone);
	if (bPtr)
		bPtr->SetTransformBoneToParent(newToParent);
	if (nif)
		nif->SetNodeTransformToParent(activeBone, newToParent);

	// Record the end state on the open undo entry so an in-progress drag is
	// already undo-able if the stroke is canceled.
	if (UndoStateProject* usp = os->editor.undoHistory.GetCurState()) {
		if (usp->undoType == UndoType::NodeTransform && usp->boneName == activeBone)
			usp->nodeEndXformToParent = newToParent;
	}

	// Live mesh update (so skinned vertices follow the bone).
	if (nif) {
        BeginAttachedPivotUpdate();
		for (auto& s : nif->GetShapes()) {
			std::vector<Vector3> verts;
			os->project->GetLiveVerts(s, verts);
			UpdateMeshVertices(s->name.get(), &verts, true, true, false);
		}
        EndAttachedPivotUpdate();
	}

	UpdateBones();
	UpdateNodes();
	ShowTransformTool();
}

void wxGLPanel::EndTransform() {
	if (!nodesMode && !bonesMode) {
		activeStroke->endStroke();
		activeStroke = nullptr;

		os->ActiveShapesUpdated(os->editor.undoHistory.GetCurState());
		if (!os->editor.bEditSlider) {
			{
				UndoStateProject* usp = os->editor.undoHistory.GetCurState();
				for (auto& uss : usp->usss) {
					auto shape = os->project->GetWorkNif()->FindBlockByName<NiShape>(uss.shapeName);
					if (shape)
						os->project->ComputeUndoRestDiffs(shape, uss);
				}
			}

			for (auto& s : os->project->GetWorkNif()->GetShapes()) {
				os->UpdateShapeSource(s);
				os->project->RefreshMorphShape(s);
			}

			if (os->project->bPose) {
                BeginAttachedPivotUpdate();
				for (auto& s : os->project->GetWorkNif()->GetShapes()) {
					std::vector<Vector3> verts;
					os->project->GetLiveVerts(s, verts);
					UpdateMeshVertices(s->name.get(), &verts, true, true, false);
				}
                EndAttachedPivotUpdate();
			}
		}
		else if (os->project->bPose) {
            BeginAttachedPivotUpdate();
			for (auto& s : os->project->GetWorkNif()->GetShapes()) {
				std::vector<Vector3> verts;
				os->project->GetLiveVerts(s, verts);
				UpdateMeshVertices(s->name.get(), &verts, true, true, false);
			}
            EndAttachedPivotUpdate();
		}
	}
	else {
		// Bones/nodes-mode: sync the AnimInfo's bone transforms out to the
		// NIF, refresh the bone-tree bad-bone icons, and mark the project
		// as modified.  In pose mode we only edited poseTranVec/poseRotVec
		// on the AnimBone -- no NIF writes, no undo, no pending changes.
		if (!boneXformPoseMode) {
			if (auto* nif = os->project->GetWorkNif()) {
				if (auto* workAnim = os->project->GetWorkAnim())
					workAnim->WriteNodesToNif(nif);
			}
			os->RefreshBoneTreeBadBoneIcons();
			os->SetPendingChanges();
		}
		boneXformPoseMode = false;
	}

	ShowTransformTool();
	os->UpdateUndoTools();
    translateBrush.setMirror(false);
    translateBrush.ClearInfluenceOrigins();
}

bool wxGLPanel::StartPivotPosition(const wxPoint& screenPos) {
	TweakPickInfo tpi;
	Mesh* hitMesh;
	bool hit = gls.CollideOverlay(screenPos.x, screenPos.y, tpi.origin, tpi.normal, &hitMesh);
	if (!hit)
		return false;

	tpi.center = pivotPosition;

	std::string mname = hitMesh->shapeName;
	if (mname.find("PivotMesh") != std::string::npos) {
        translateBrush.ConfigureManualPivot();
		switch (mname[0]) {
			case 'X':
				tpi.view = Vector3(1.0f, 0.0f, 0.0f);
				tpi.normal = Vector3(0.0f, 0.0f, 1.0f);
				break;
			case 'Y':
				tpi.view = Vector3(0.0f, 1.0f, 0.0f);
				tpi.normal = Vector3(0.0f, 0.0f, 1.0f);
				break;
			case 'Z':
				tpi.view = Vector3(0.0f, 0.0f, 1.0f);
				tpi.normal = Vector3(1.0f, 0.0f, 0.0f);
				break;
		}
	}
	else
		return false;

	std::vector<Mesh*> strokeMeshes{hitMesh};
	activeStroke = std::make_unique<TweakStroke>(strokeMeshes, &translateBrush, *os->editor.undoHistory.PushState());
	activeStroke->beginStroke(tpi);

	XPivotMesh->bVisible = false;
	YPivotMesh->bVisible = false;
	ZPivotMesh->bVisible = false;
	PivotCenterMesh->bVisible = false;
	hitMesh->bVisible = true;
	return true;
}

void wxGLPanel::UpdatePivotPosition(const wxPoint& screenPos) {
	TweakPickInfo tpi;
	Vector3 pn;
	float pd;

	translateBrush.GetWorkingPlane(pn, pd);
	gls.CollidePlane(screenPos.x, screenPos.y, tpi.origin, pn, pd);

	activeStroke->updateStroke(tpi);
}

void wxGLPanel::EndPivotPosition() {
	activeStroke->endStroke();

	std::vector<Mesh*> refMeshes = activeStroke->GetRefMeshes();
	if (refMeshes.size() > 0) {
		UndoStateShape& uss = activeStroke->usp.usss[0];
		if (uss.pointStartState.size() > 0 && uss.pointEndState.size() > 0) {
			Vector3& pivotStartStatePos = uss.pointStartState[0];
			Vector3& pivotEndStatePos = uss.pointEndState[0];
			Vector3 pivotDiff = pivotEndStatePos - pivotStartStatePos;
			pivotPosition += pivotDiff;
		}
	}

	activeStroke = nullptr;
	ShowPivot();
}

void wxGLPanel::ShowRotationCenter(bool show) {
	if (show) {
		RotationCenterMesh = gls.AddVis3dSphere(gls.camRotOffset, 0.08f, Vector3(1.0f, 0.0f, 1.0f), "RotationCenterMesh");
		RotationCenterMesh->prop.alpha = 0.25f;
		RotationCenterMesh->bVisible = true;

		RotationCenterMeshRingX = gls.AddVis3dRing(gls.camRotOffset, Vector3(1.0f, 0.0f, 0.0f), 0.25f, 0.01f, Vector3(1.0f, 0.0f, 0.0f), "RotationCenterMeshRingX");
		RotationCenterMeshRingX->prop.alpha = 0.25f;
		RotationCenterMeshRingX->bVisible = true;

		RotationCenterMeshRingY = gls.AddVis3dRing(gls.camRotOffset, Vector3(0.0f, 1.0f, 0.0f), 0.25f, 0.01f, Vector3(0.0f, 1.0f, 0.0f), "RotationCenterMeshRingY");
		RotationCenterMeshRingY->prop.alpha = 0.25f;
		RotationCenterMeshRingY->bVisible = true;

		RotationCenterMeshRingZ = gls.AddVis3dRing(gls.camRotOffset, Vector3(0.0f, 0.0f, 1.0f), 0.25f, 0.01f, Vector3(0.0f, 0.0f, 1.0f), "RotationCenterMeshRingZ");
		RotationCenterMeshRingZ->prop.alpha = 0.25f;
		RotationCenterMeshRingZ->bVisible = true;
	}
	else {
		if (RotationCenterMesh) {
			RotationCenterMesh->bVisible = false;
			RotationCenterMeshRingX->bVisible = false;
			RotationCenterMeshRingY->bVisible = false;
			RotationCenterMeshRingZ->bVisible = false;
		}
	}
}

void wxGLPanel::ShowTransformTool(bool show) {
    UpdateOriginFrames();
	UpdateTransformCenter();

	if (show) {
        XMoveMesh = gls.AddVis3dArrow(xformCenter, gizmoFrame.x, 0.04f, 0.15f, 1.75f, Vector3(1.0f, 0.0f, 0.0f), "XMoveMesh");
		XMoveMesh->prop.alpha = 0.6f;
        YMoveMesh = gls.AddVis3dArrow(xformCenter, gizmoFrame.y, 0.04f, 0.15f, 1.75f, Vector3(0.0f, 1.0f, 0.0f), "YMoveMesh");
		YMoveMesh->prop.alpha = 0.6f;
        ZMoveMesh = gls.AddVis3dArrow(xformCenter, gizmoFrame.z, 0.04f, 0.15f, 1.75f, Vector3(0.0f, 0.0f, 1.0f), "ZMoveMesh");
		ZMoveMesh->prop.alpha = 0.6f;

        XRotateMesh = gls.AddVis3dRing(xformCenter, gizmoFrame.x, 1.25f, 0.04f, Vector3(1.0f, 0.0f, 0.0f), "XRotateMesh");
		XRotateMesh->prop.alpha = 0.6f;
        YRotateMesh = gls.AddVis3dRing(xformCenter, gizmoFrame.y, 1.25f, 0.04f, Vector3(0.0f, 1.0f, 0.0f), "YRotateMesh");
		YRotateMesh->prop.alpha = 0.6f;
        ZRotateMesh = gls.AddVis3dRing(xformCenter, gizmoFrame.z, 1.25f, 0.04f, Vector3(0.0f, 0.0f, 1.0f), "ZRotateMesh");
		ZRotateMesh->prop.alpha = 0.6f;

        XScaleMesh = gls.AddVis3dCube(xformCenter + gizmoFrame.x * 0.75f, gizmoFrame.x, 0.12f, Vector3(1.0f, 0.0f, 0.0f), "XScaleMesh");
        YScaleMesh = gls.AddVis3dCube(xformCenter + gizmoFrame.y * 0.75f, gizmoFrame.y, 0.12f, Vector3(0.0f, 1.0f, 0.0f), "YScaleMesh");
        ZScaleMesh = gls.AddVis3dCube(xformCenter + gizmoFrame.z * 0.75f, gizmoFrame.z, 0.12f, Vector3(0.0f, 0.0f, 1.0f), "ZScaleMesh");
        ScaleUniformMesh = gls.AddVis3dCube(xformCenter, gizmoFrame.x, 0.15f, Vector3(0.0f, 0.0f, 0.0f), "ScaleUniformMesh");

		lastCenterDistance = 0.0f;

		XMoveMesh->bVisible = true;
		YMoveMesh->bVisible = true;
		ZMoveMesh->bVisible = true;
		XRotateMesh->bVisible = true;
		YRotateMesh->bVisible = true;
		ZRotateMesh->bVisible = true;
		XScaleMesh->bVisible = true;
		YScaleMesh->bVisible = true;
		ZScaleMesh->bVisible = true;
		ScaleUniformMesh->bVisible = true;

		if (XPivotMesh) {
			XPivotMesh->bVisible = false;
			YPivotMesh->bVisible = false;
			ZPivotMesh->bVisible = false;
			PivotCenterMesh->bVisible = false;
		}

		if (nodesMode || bonesMode) {
			// Only move and rotate gizmos are supported for bones/nodes.
			XScaleMesh->bVisible = false;
			YScaleMesh->bVisible = false;
			ZScaleMesh->bVisible = false;
			ScaleUniformMesh->bVisible = false;
		}
	}
	else {
		if (XMoveMesh) {
			XMoveMesh->bVisible = false;
			YMoveMesh->bVisible = false;
			ZMoveMesh->bVisible = false;
			XRotateMesh->bVisible = false;
			YRotateMesh->bVisible = false;
			ZRotateMesh->bVisible = false;
			XScaleMesh->bVisible = false;
			YScaleMesh->bVisible = false;
			ZScaleMesh->bVisible = false;
			ScaleUniformMesh->bVisible = false;
		}

		if (XPivotMesh && pivotMode) {
			XPivotMesh->bVisible = true;
			YPivotMesh->bVisible = true;
			ZPivotMesh->bVisible = true;
			PivotCenterMesh->bVisible = true;
		}
	}

	UpdateTransformTool();
	gls.RenderOneFrame();
}

void wxGLPanel::UpdateTransformCenter() {
    // Keep the center fixed for the duration of a transform stroke.
    if (!nodesMode && !bonesMode && isTransforming && !attachedPivotAnchors.empty())
        return;

    if (!nodesMode && !bonesMode && ResolveAttachedPivotCenter(xformCenter))
        return;

	bool centerSet = false;

	if (pivotMode) {
		xformCenter = pivotPosition;
		centerSet = true;
	}
	else if (nodesMode || bonesMode) {
		std::string activeBone = os->GetActiveBone();
		if (!activeBone.empty()) {
			auto boneMesh = gls.GetOverlay("BP_" + activeBone);
			if (boneMesh) {
				xformCenter = boneMesh->verts[0];
				centerSet = true;
			}
			else {
				auto nodeMesh = gls.GetOverlay("P_" + activeBone);
				if (nodeMesh) {
					xformCenter = nodeMesh->verts[0];
					centerSet = true;
				}
			}
		}
	}


	if (!centerSet)
		xformCenter = gls.GetActiveCenter();
}

bool wxGLPanel::ResolvePivotAnchorCenter(const std::vector<PivotAnchor>& anchors, Vector3& center) {
    std::vector<MeshVertexAnchorRef> resolvedAnchors;
    resolvedAnchors.reserve(anchors.size());

    // Keep all markers available for editing when no radius has been set yet.
    const bool activeOnly = individualOrigins && std::any_of(anchors.begin(), anchors.end(),
        [](const PivotAnchor& anchor) { return anchor.radius > EPSILON; });
    for (const auto& anchor : anchors)
        if (!activeOnly || anchor.radius > EPSILON)
            resolvedAnchors.push_back({gls.GetMesh(anchor.shapeName), anchor.vertexIndex});

    return CalculateMeshVertexAnchorCentroid(resolvedAnchors, center);
}

bool wxGLPanel::ResolveAttachedPivotCenter(Vector3& center) {
    return ResolvePivotAnchorCenter(attachedPivotAnchors, center);
}

void wxGLPanel::ClearAttachedPivotMarkers() {
    for (size_t i = 0; i < attachedPivotMarkerCount; ++i) {
        for (int axis = 0; axis < 3; ++axis)
            gls.DeleteOverlay("OriginAxis" + std::to_string(axis) + "_" + std::to_string(i));
        gls.DeleteOverlay("AttachedPivotAnchor_" + std::to_string(i));
        gls.DeleteOverlay("AttachedPivotAnchorRadius_" + std::to_string(i));
    }
    attachedPivotMarkerCount = 0;
    gls.DeleteOverlay("AttachedPivotCenter");
}

void wxGLPanel::UpdateAttachedPivotMarkers(const Vector3& center) {
    UpdateOriginFrames();
    const auto& anchors = pivotAnchorCaptureActive ? pendingPivotAnchors : attachedPivotAnchors;
    // Keep newly picked vertices visible until capture ends, even with hidden markers.
    const float markerAlpha = std::max(pivotAnchorCaptureActive ? 0.35f : 0.0f, 1.0f - pivotMarkerTransparency);
    for (size_t i = 0; i < anchors.size(); ++i) {
        Mesh* mesh = gls.GetMesh(anchors[i].shapeName);
        if (!mesh || anchors[i].vertexIndex < 0 || anchors[i].vertexIndex >= mesh->nVerts)
            continue;

        const Vector3 pos = mesh->TransformPosMeshToModel(mesh->verts[anchors[i].vertexIndex]);
        Vector3 normal(0.0f, 0.0f, 1.0f);
        if (mesh->norms) {
            normal = mesh->TransformDirMeshToModel(mesh->norms[anchors[i].vertexIndex]);
            const float normalLength = normal.length();
            if (normalLength > EPSILON)
                normal /= normalLength;
            else
                normal = Vector3(0.0f, 0.0f, 1.0f);
        }

        const bool selected = activeTool == ToolID::OriginRadius && static_cast<int>(i) == selectedPivotAnchorIndex;
        Mesh* marker = gls.AddVis3dSphere(pos, 0.035f, selected ? Vector3(0.65f, 1.0f, 0.8f) : Vector3(0.2f, 0.85f, 1.0f), "AttachedPivotAnchor_" + std::to_string(i));
        if (marker) {
            marker->prop.alpha = markerAlpha;
            // The radius tool picks markers in screen space. Keep the marker
            // from intercepting an overlapping transform handle.
            marker->bvh.reset();
        }

        if (showOriginAxes && i < anchorFrames.size()) {
            const auto& frame = anchorFrames[i];
            const Vector3 colors[] = {{1,0,0}, {0,1,0}, {0,0,1}};
            for (int axis = 0; axis < 3; ++axis) {
                auto* line = gls.AddVisSeg(pos, pos + frame.ToModel(colors[axis]) * 0.2f,
                    "OriginAxis" + std::to_string(axis) + "_" + std::to_string(i));
                if (line) {
                    line->color = colors[axis];
                    line->prop.alpha = markerAlpha;
                }
            }
        }
        const std::string radiusName = "AttachedPivotAnchorRadius_" + std::to_string(i);
        if (individualOrigins && anchors[i].radius > EPSILON) {
            const float ringThickness = std::max(0.004f, anchors[i].radius * 0.015f);
            Mesh* radiusRing = gls.AddVis3dRing(pos, normal, anchors[i].radius, ringThickness, Vector3(0.2f, 0.85f, 1.0f), radiusName);
            if (radiusRing) {
                radiusRing->prop.alpha = markerAlpha;
                radiusRing->bvh.reset();
            }
        }
        else {
            gls.DeleteOverlay(radiusName);
        }
        attachedPivotMarkerCount = i + 1;
    }

    Mesh* centerMarker = gls.AddVis3dSphere(center, 0.075f, Vector3(1.0f, 0.65f, 0.1f), "AttachedPivotCenter");
    if (centerMarker) {
        centerMarker->prop.alpha = markerAlpha;
        centerMarker->bvh.reset();
    }
}

void wxGLPanel::UpdateAttachedPivot() {
    if (attachedPivotAnchors.empty() && pendingPivotAnchors.empty() && !attachedPivotMarkerCount)
        return;

    if (attachedPivotUpdateDepth > 0) {
        attachedPivotDirty = true;
        return;
    }

    attachedPivotDirty = false;
    ClearAttachedPivotMarkers();

    Vector3 center;
    if (pivotAnchorCaptureActive) {
        if (pendingPivotAnchors.empty()) {
            gls.RenderOneFrame();
            return;
        }
        if (!ResolvePivotAnchorCenter(pendingPivotAnchors, center))
            return;
        UpdateAttachedPivotMarkers(center);
    }
    else if (ResolveAttachedPivotCenter(center)) {
        UpdateAttachedPivotMarkers(center);
        if (transformMode && !isTransforming) {
            ShowTransformTool();
            return;
        }
    }
    else if (!attachedPivotAnchors.empty()) {
        InvalidateAttachedPivot();
    }

    gls.RenderOneFrame();
}

void wxGLPanel::SetIndividualOrigins(bool enabled) {
    individualOrigins = enabled;
    os->UpdatePivotAnchorTools(pivotAnchorCaptureActive, !pivotAnchorCaptureActive && HasPivotAnchors());
    isSelectingPivotAnchor = false;
    isAdjustingPivotAnchorRadius = false;
    selectedPivotAnchorIndex = -1;
    os->CloseBrushSettings();
    UpdateAttachedPivot();
}

void wxGLPanel::SelectOrigin(int index) {
    if (index >= 0 && index < static_cast<int>(attachedPivotAnchors.size())) {
        selectedPivotAnchorIndex = index;
        UpdateAttachedPivot();
    }
}

void wxGLPanel::SetSelectedPivotAnchorRadius(float radius) {
    if (pivotAnchorCaptureActive || selectedPivotAnchorIndex < 0 || selectedPivotAnchorIndex >= static_cast<int>(attachedPivotAnchors.size()) || !std::isfinite(radius))
        return;

    const float newRadius = std::clamp(radius, 0.0f, 1000.0f);
    attachedPivotAnchors[selectedPivotAnchorIndex].radius = newRadius;
    UpdateAttachedPivot();
}

void wxGLPanel::SetPivotMarkerTransparency(float transparency) {
    pivotMarkerTransparency = std::clamp(transparency, 0.0f, 1.0f);
    UpdateAttachedPivot();
}

bool wxGLPanel::StartPivotAnchorInteraction(const wxPoint& screenPos) {
    if (!individualOrigins || pivotAnchorCaptureActive || attachedPivotAnchors.empty() || !os
        || (os->currentTabButton != os->meshTabButton && os->currentTabButton != os->lightsTabButton))
        return false;

    Vector3 ray, eye;
    gls.GetPickRay(screenPos.x, screenPos.y, nullptr, ray, eye);
    float bestDistance = std::numeric_limits<float>::max();
    int bestIndex = -1;
    bool hitRadius = false;
    Vector3 bestPosition;
    Vector3 bestNormal(0.0f, 0.0f, 1.0f);

    for (size_t i = 0; i < attachedPivotAnchors.size(); ++i) {
        const PivotAnchor& anchor = attachedPivotAnchors[i];
        Mesh* mesh = gls.GetMesh(anchor.shapeName);
        if (!mesh || anchor.vertexIndex < 0 || anchor.vertexIndex >= mesh->nVerts)
            continue;

        const Vector3 position = mesh->TransformPosMeshToModel(mesh->verts[anchor.vertexIndex]);
        Vector3 normal(0.0f, 0.0f, 1.0f);
        if (mesh->norms) {
            normal = mesh->TransformDirMeshToModel(mesh->norms[anchor.vertexIndex]);
            const float normalLength = normal.length();
            if (normalLength > EPSILON)
                normal /= normalLength;
            else
                normal = Vector3(0.0f, 0.0f, 1.0f);
        }

        float markerX = 0.0f;
        float markerY = 0.0f;
        if (!gls.ProjectPointToViewport(position, markerX, markerY))
            continue;

        const float markerDistance = std::hypot(static_cast<float>(screenPos.x) - markerX, static_cast<float>(screenPos.y) - markerY);
        const float depth = (position - eye).dot(ray);
        const bool onSphere = depth >= 0 && (eye + ray * depth).DistanceTo(position) <= 0.035f;
        if ((onSphere || markerDistance <= FromDIP(12)) && (hitRadius || markerDistance < bestDistance)) {
            bestDistance = markerDistance;
            bestIndex = static_cast<int>(i);
            hitRadius = false;
            bestPosition = position;
            bestNormal = normal;
        }

        if (anchor.radius <= EPSILON)
            continue;

        const Vector3 reference = std::fabs(normal.z) < 0.9f ? Vector3(0.0f, 0.0f, 1.0f) : Vector3(0.0f, 1.0f, 0.0f);
        Vector3 tangent = normal.cross(reference);
        const float tangentLength = tangent.length();
        if (tangentLength <= EPSILON)
            continue;
        tangent /= tangentLength;
        Vector3 bitangent = normal.cross(tangent);
        const float bitangentLength = bitangent.length();
        if (bitangentLength <= EPSILON)
            continue;
        bitangent /= bitangentLength;

        float ringDistance = std::numeric_limits<float>::max();
        Vector2 previous;
        bool projected = false;
        for (int sample = 0; sample <= 48; ++sample) {
            const float angle = 6.2831853071795864769f * static_cast<float>(sample) / 48.0f;
            const Vector3 ringPoint = position + tangent * (std::cos(angle) * anchor.radius) + bitangent * (std::sin(angle) * anchor.radius);
            float ringX = 0.0f;
            float ringY = 0.0f;
            if (!gls.ProjectPointToViewport(ringPoint, ringX, ringY)) {
                projected = false;
                continue;
            }
            const Vector2 current(ringX, ringY);
            if (projected)
                ringDistance = std::min(ringDistance, OriginSegmentDistance(
                    Vector2(float(screenPos.x), float(screenPos.y)), previous, current));
            previous = current;
            projected = true;
        }

        if ((bestIndex < 0 || hitRadius) && ringDistance <= FromDIP(7) && ringDistance < bestDistance) {
            bestDistance = ringDistance;
            bestIndex = static_cast<int>(i);
            hitRadius = true;
            bestPosition = position;
            bestNormal = normal;
        }
    }

    if (bestIndex < 0)
        return false;

    SelectOrigin(bestIndex);

    if (hitRadius) {
        pivotAnchorRadiusDragOrigin = bestPosition;
        pivotAnchorRadiusDragNormal = bestNormal;
        pivotAnchorRadiusDragPlaneDist = bestPosition.dot(bestNormal);
        isAdjustingPivotAnchorRadius = true;
        UpdatePivotAnchorRadius(screenPos);
    }
    else {
        isSelectingPivotAnchor = true;
    }
    return true;
}

void wxGLPanel::UpdatePivotAnchorRadius(const wxPoint& screenPos) {
    if (!isAdjustingPivotAnchorRadius || selectedPivotAnchorIndex < 0 || selectedPivotAnchorIndex >= static_cast<int>(attachedPivotAnchors.size()))
        return;

    Vector3 point;
    if (!gls.CollidePlane(screenPos.x, screenPos.y, point, pivotAnchorRadiusDragNormal, pivotAnchorRadiusDragPlaneDist))
        return;

    SetSelectedPivotAnchorRadius(pivotAnchorRadiusDragOrigin.DistanceTo(point));
}

void wxGLPanel::EndPivotAnchorRadiusDrag() {
    isAdjustingPivotAnchorRadius = false;
}

void wxGLPanel::BeginAttachedPivotUpdate() {
    ++attachedPivotUpdateDepth;
}

void wxGLPanel::EndAttachedPivotUpdate() {
    if (attachedPivotUpdateDepth <= 0)
        return;
    if (--attachedPivotUpdateDepth == 0 && attachedPivotDirty)
        UpdateAttachedPivot();
}

void wxGLPanel::MarkAttachedPivotDirty(const std::string& shapeName) {
    auto referencesShape = [&shapeName](const std::vector<PivotAnchor>& anchors) {
        return std::any_of(anchors.begin(), anchors.end(), [&shapeName](const PivotAnchor& anchor) {
            return anchor.shapeName == shapeName;
        });
    };

    if (!referencesShape(attachedPivotAnchors) && !referencesShape(pendingPivotAnchors))
        return;

    attachedPivotDirty = true;
    if (attachedPivotUpdateDepth == 0)
        UpdateAttachedPivot();
}

void wxGLPanel::InvalidateAttachedPivot() {
    ClearAttachedPivot();
    if (transformMode && !isTransforming)
        ShowTransformTool();
    else
        gls.RenderOneFrame();
}

void wxGLPanel::ClearAttachedPivot() {
    ClearAttachedPivotMarkers();
    attachedPivotAnchors.clear();
    pendingPivotAnchors.clear();
    pivotAnchorCaptureActive = false;
    isCapturingPivotAnchor = false;
    isSelectingPivotAnchor = false;
    isAdjustingPivotAnchorRadius = false;
    selectedPivotAnchorIndex = -1;
    attachedPivotDirty = false;
    if (os) {
        os->UpdatePivotAnchorTools(false, false);
        os->CloseBrushSettings();
    }
}

void wxGLPanel::InvalidatePivotAnchorsForShape(const std::string& shapeName) {
    auto referencesShape = [&shapeName](const std::vector<PivotAnchor>& anchors) {
        return std::any_of(anchors.begin(), anchors.end(), [&shapeName](const PivotAnchor& anchor) {
            return anchor.shapeName == shapeName;
        });
    };

    if (referencesShape(attachedPivotAnchors) || referencesShape(pendingPivotAnchors))
        InvalidateAttachedPivot();
}

void wxGLPanel::ClearPivotAnchors() {
    InvalidateAttachedPivot();
}

void wxGLPanel::CancelPivotAnchorCapture() {
    if (!pivotAnchorCaptureActive)
        return;
    pivotAnchorCaptureActive = false;
    pendingPivotAnchors.clear();
    selectedPivotAnchorIndex = pivotSelectionBeforeCapture;
    UpdateAttachedPivot();
    if (os) {
        os->UpdatePivotAnchorTools(false, !attachedPivotAnchors.empty());
        os->CloseBrushSettings();
    }
}

void wxGLPanel::BeginPivotAnchorCapture() {
    if (pivotAnchorCaptureActive || !os || (os->animation && os->animation->IsPlaying()) || (os->physicsPreview && os->physicsPreview->IsPumping()))
        return;
    pivotSelectionBeforeCapture = selectedPivotAnchorIndex;
    pendingPivotAnchors = attachedPivotAnchors;
    pivotAnchorCaptureActive = true;
    selectedPivotAnchorIndex = -1;
    os->CloseBrushSettings();
    os->UpdatePivotAnchorTools(true, false);
    SetFocus();
    UpdateAttachedPivot();
}

bool wxGLPanel::CapturePivotAnchor(const wxPoint& screenPos) {
    if (!pivotAnchorCaptureActive || !os || (os->animation && os->animation->IsPlaying()) || (os->physicsPreview && os->physicsPreview->IsPumping()))
        return false;

    GLSurface::CursorHitResult hit;
    if (!gls.UpdateCursor(screenPos.x, screenPos.y, true, &hit) || !hit.hitMesh || hit.hoverPoint < 0)
        return false;

    auto it = std::find_if(pendingPivotAnchors.begin(), pendingPivotAnchors.end(), [&hit](const PivotAnchor& anchor) {
        return anchor.shapeName == hit.hitMeshName && anchor.vertexIndex == hit.hoverPoint;
    });
    if (it == pendingPivotAnchors.end())
        pendingPivotAnchors.push_back({hit.hitMeshName, hit.hoverPoint});
    else
        pendingPivotAnchors.erase(it);

    UpdateAttachedPivot();
    return true;
}

void wxGLPanel::CommitPivotAnchorCapture() {
    if (!pivotAnchorCaptureActive)
        return;
    if (pendingPivotAnchors.empty()) {
        ClearPivotAnchors();
        return;
    }
    attachedPivotAnchors = pendingPivotAnchors;
    pendingPivotAnchors.clear();
    pivotAnchorCaptureActive = false;
    selectedPivotAnchorIndex = -1;
    UpdateAttachedPivot();
    if (os)
        os->UpdatePivotAnchorTools(false, !attachedPivotAnchors.empty());
}

void wxGLPanel::UpdateTransformTool() {
	if (!transformMode)
		return;

	if (!XMoveMesh)
		return;

	Vector3 unprojected;
	gls.UnprojectCamera(unprojected);

	if (lastCenterDistance != 0.0f) {
		float factor = 1.0f / lastCenterDistance;
		XMoveMesh->ScaleVertices(xformCenter, factor);
		YMoveMesh->ScaleVertices(xformCenter, factor);
		ZMoveMesh->ScaleVertices(xformCenter, factor);

		XRotateMesh->ScaleVertices(xformCenter, factor);
		YRotateMesh->ScaleVertices(xformCenter, factor);
		ZRotateMesh->ScaleVertices(xformCenter, factor);

		XScaleMesh->ScaleVertices(xformCenter, factor);
		YScaleMesh->ScaleVertices(xformCenter, factor);
		ZScaleMesh->ScaleVertices(xformCenter, factor);
		ScaleUniformMesh->ScaleVertices(xformCenter, factor);
	}

	lastCenterDistance = unprojected.DistanceTo(xformCenter) / 15.0f;

	XMoveMesh->ScaleVertices(xformCenter, lastCenterDistance);
	YMoveMesh->ScaleVertices(xformCenter, lastCenterDistance);
	ZMoveMesh->ScaleVertices(xformCenter, lastCenterDistance);

	XRotateMesh->ScaleVertices(xformCenter, lastCenterDistance);
	YRotateMesh->ScaleVertices(xformCenter, lastCenterDistance);
	ZRotateMesh->ScaleVertices(xformCenter, lastCenterDistance);

	XScaleMesh->ScaleVertices(xformCenter, lastCenterDistance);
	YScaleMesh->ScaleVertices(xformCenter, lastCenterDistance);
	ZScaleMesh->ScaleVertices(xformCenter, lastCenterDistance);
	ScaleUniformMesh->ScaleVertices(xformCenter, lastCenterDistance);
}

void wxGLPanel::ShowPivot(bool show) {
	if (show) {
		XPivotMesh = gls.AddVis3dArrow(pivotPosition, Vector3(1.0f, 0.0f, 0.0f), 0.03f, 0.1f, 1.0f, Vector3(1.0f, 0.0f, 0.0f), "XPivotMesh");
		YPivotMesh = gls.AddVis3dArrow(pivotPosition, Vector3(0.0f, 1.0f, 0.0f), 0.03f, 0.1f, 1.0f, Vector3(0.0f, 1.0f, 0.0f), "YPivotMesh");
		ZPivotMesh = gls.AddVis3dArrow(pivotPosition, Vector3(0.0f, 0.0f, 1.0f), 0.03f, 0.1f, 1.0f, Vector3(0.0f, 0.0f, 1.0f), "ZPivotMesh");
		PivotCenterMesh = gls.AddVis3dCube(pivotPosition, Vector3(1.0f, 0.0f, 0.0f), 0.075f, Vector3(0.0f, 0.0f, 0.0f), "PivotCenterMesh");

		XPivotMesh->bVisible = true;
		YPivotMesh->bVisible = true;
		ZPivotMesh->bVisible = true;
		PivotCenterMesh->bVisible = true;

		lastCenterPivotDistance = 0.0f;
	}
	else {
		if (XPivotMesh) {
			XPivotMesh->bVisible = false;
			YPivotMesh->bVisible = false;
			ZPivotMesh->bVisible = false;
			PivotCenterMesh->bVisible = false;
		}
	}

	UpdatePivot();
	gls.RenderOneFrame();
}

void wxGLPanel::UpdatePivot() {
	if (!pivotMode)
		return;

	if (!XPivotMesh)
		return;

	Vector3 unprojected;
	gls.UnprojectCamera(unprojected);

	if (lastCenterPivotDistance != 0.0f) {
		float factor = 1.0f / lastCenterPivotDistance;
		XPivotMesh->ScaleVertices(pivotPosition, factor);
		YPivotMesh->ScaleVertices(pivotPosition, factor);
		ZPivotMesh->ScaleVertices(pivotPosition, factor);
		PivotCenterMesh->ScaleVertices(pivotPosition, factor);
	}

	lastCenterPivotDistance = unprojected.DistanceTo(pivotPosition) / 15.0f;

	XPivotMesh->ScaleVertices(pivotPosition, lastCenterPivotDistance);
	YPivotMesh->ScaleVertices(pivotPosition, lastCenterPivotDistance);
	ZPivotMesh->ScaleVertices(pivotPosition, lastCenterPivotDistance);
	PivotCenterMesh->ScaleVertices(pivotPosition, lastCenterPivotDistance);
}

void wxGLPanel::SetTransformMode(bool on) {
	transformMode = on;
	ShowTransformTool(on);
}

void wxGLPanel::SetPivotMode(bool on) {
	pivotMode = on;
	ShowPivot(on);

	if (transformMode)
		ShowTransformTool();
}
