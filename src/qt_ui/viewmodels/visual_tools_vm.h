#pragma once

#include <libaegisub/signal.h>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <array>
#include <functional>
#include <vector>
#include <string>

#include "../ass_tag_utils.h"

class AssDialogue;
class AssFile;
class AssStyle;
class SubtitleGridModel;
class UndoManager;
class VideoViewModel;

class VisualToolsViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int activeTool READ activeTool WRITE setActiveTool NOTIFY activeToolChanged)
    Q_PROPERTY(int playResX READ playResX NOTIFY visualStateChanged)
    Q_PROPERTY(int playResY READ playResY NOTIFY visualStateChanged)
    Q_PROPERTY(bool hasActiveLine READ hasActiveLine NOTIFY visualStateChanged)
    Q_PROPERTY(double posX READ posX NOTIFY visualStateChanged)
    Q_PROPERTY(double posY READ posY NOTIFY visualStateChanged)
    Q_PROPERTY(bool hasExplicitPos READ hasExplicitPos NOTIFY visualStateChanged)
    Q_PROPERTY(double moveX1 READ moveX1 NOTIFY visualStateChanged)
    Q_PROPERTY(double moveY1 READ moveY1 NOTIFY visualStateChanged)
    Q_PROPERTY(double moveX2 READ moveX2 NOTIFY visualStateChanged)
    Q_PROPERTY(double moveY2 READ moveY2 NOTIFY visualStateChanged)
    Q_PROPERTY(bool hasExplicitMove READ hasExplicitMove NOTIFY visualStateChanged)
    Q_PROPERTY(double rotZ READ rotZ NOTIFY visualStateChanged)
    Q_PROPERTY(double rotX READ rotX NOTIFY visualStateChanged)
    Q_PROPERTY(double rotY READ rotY NOTIFY visualStateChanged)
    Q_PROPERTY(double shearX READ shearX NOTIFY visualStateChanged)
    Q_PROPERTY(double shearY READ shearY NOTIFY visualStateChanged)
    Q_PROPERTY(double orgX READ orgX NOTIFY visualStateChanged)
    Q_PROPERTY(double orgY READ orgY NOTIFY visualStateChanged)
    Q_PROPERTY(bool hasExplicitOrg READ hasExplicitOrg NOTIFY visualStateChanged)
    Q_PROPERTY(double scaleX READ scaleX NOTIFY visualStateChanged)
    Q_PROPERTY(double scaleY READ scaleY NOTIFY visualStateChanged)
    Q_PROPERTY(int clipX1 READ clipX1 NOTIFY visualStateChanged)
    Q_PROPERTY(int clipY1 READ clipY1 NOTIFY visualStateChanged)
    Q_PROPERTY(int clipX2 READ clipX2 NOTIFY visualStateChanged)
    Q_PROPERTY(int clipY2 READ clipY2 NOTIFY visualStateChanged)
    Q_PROPERTY(bool hasRectClip READ hasRectClip NOTIFY visualStateChanged)
    Q_PROPERTY(bool hasVectorClip READ hasVectorClip NOTIFY visualStateChanged)
    Q_PROPERTY(bool vectorClipInverse READ vectorClipInverse NOTIFY visualStateChanged)
    Q_PROPERTY(int vectorClipScale READ vectorClipScale NOTIFY visualStateChanged)
    Q_PROPERTY(int vectorClipMode READ vectorClipMode WRITE setVectorClipMode NOTIFY vectorClipModeChanged)
    Q_PROPERTY(QVariantList vectorClipPath READ vectorClipPath NOTIFY visualStateChanged)
    Q_PROPERTY(QVariantList vectorClipNodes READ vectorClipNodes NOTIFY visualStateChanged)
    Q_PROPERTY(QVariantList perspectiveQuad READ perspectiveQuad NOTIFY visualStateChanged)
    Q_PROPERTY(double gridZScale READ gridZScale NOTIFY visualStateChanged)
    Q_PROPERTY(double perspectiveGridScale READ perspectiveGridScale NOTIFY visualStateChanged)
    Q_PROPERTY(QString hoverCoordText READ hoverCoordText NOTIFY hoverCoordTextChanged)

public:
    enum Tool {
        Standard = 0,
        DragPos = 1,
        Move = 2,
        RotateZ = 3,
        Scale = 4,
        RectClip = 5,
        RotateXY = 6,
        VectorClip = 7,
        Perspective = 8,
    };
    Q_ENUM(Tool)

    /// Subtools of the vector clip tool, mirroring VisualToolVectorClipMode.
    enum VectorClipMode { VClipDrag = 0, VClipLine = 1, VClipBicubic = 2,
                          VClipConvert = 3, VClipInsert = 4, VClipRemove = 5 };
    Q_ENUM(VectorClipMode)

    VisualToolsViewModel(AssFile *file, SubtitleGridModel *gridModel,
                         VideoViewModel *videoVM, UndoManager *undoManager);

    int activeTool() const { return active_tool_; }
    void setActiveTool(int tool);
    int playResX() const { return play_res_x_; }
    int playResY() const { return play_res_y_; }
    bool hasActiveLine() const { return has_active_line_; }
    double posX() const { return pos_x_; }
    double posY() const { return pos_y_; }
    bool hasExplicitPos() const { return has_explicit_pos_; }
    double moveX1() const { return move_x1_; }
    double moveY1() const { return move_y1_; }
    double moveX2() const { return move_x2_; }
    double moveY2() const { return move_y2_; }
    bool hasExplicitMove() const { return has_explicit_move_; }
    double rotZ() const { return rot_z_; }
    double rotX() const { return rot_x_; }
    double rotY() const { return rot_y_; }
    double shearX() const { return shear_x_; }
    double shearY() const { return shear_y_; }
    double orgX() const { return org_x_; }
    double orgY() const { return org_y_; }
    bool hasExplicitOrg() const { return has_explicit_org_; }
    double scaleX() const { return scale_x_; }
    double scaleY() const { return scale_y_; }
    int clipX1() const { return clip_x1_; }
    int clipY1() const { return clip_y1_; }
    int clipX2() const { return clip_x2_; }
    int clipY2() const { return clip_y2_; }
    bool hasRectClip() const { return has_rect_clip_; }
    bool hasVectorClip() const { return vector_clip_.found; }
    bool vectorClipInverse() const { return vector_clip_.inverse; }
    int vectorClipScale() const { return vector_clip_.scale; }
    int vectorClipMode() const { return vector_clip_mode_; }
    void setVectorClipMode(int mode);
    QVariantList vectorClipPath() const;
    QVariantList vectorClipNodes() const;
    QVariantList perspectiveQuad() const;
    double gridZScale() const { return grid_z_scale_; }
    double perspectiveGridScale() const { return perspective_grid_scale_; }
    QString hoverCoordText() const { return hover_coord_text_; }

    bool beginDrag();
    void translateSelectionTo(double sx, double sy);
    void updatePos(double dx, double dy, bool translate);
    void updateMoveEndpoint(bool end, double dx, double dy);
    void updateOrigin(double dx, double dy);
    void updateRotationZ(double angleDeg);
    void updateRotationXY(double frx, double fry);
    void updateScale(double sx, double sy);
    void updateRectClip(int x1, int y1, int x2, int y2);
    /// Move one vector clip node. `curve`/`point` match vectorClipNodes().
    bool moveVectorNode(int curve, int point, double sx, double sy);
    /// Split the closest segment at the point nearest to (sx, sy).
    bool insertVectorNode(double sx, double sy);
    /// Delete a whole node: line/bicubic endpoints merge, control handles flatten.
    bool deleteVectorNode(int curve, int point);
    /// Convert the given segment between line and cubic bezier.
    bool convertVectorSegment(int curve);
    /// Index of the segment closest to (sx, sy), or -1 when there is no path.
    int closestVectorCurve(double sx, double sy) const;
    /// Append a node at (sx, sy), continuing from the current end point.
    bool appendVectorNode(double sx, double sy, bool cubic);
    /// Move one corner (0..3) or the whole quad when `index` is 4.
    bool updatePerspectiveHandle(int index, double sx, double sy,
                                 bool shift, bool ctrl, bool alt);
    void endDrag();
    void setHoverCoord(double sx, double sy);
    void clearHoverCoord();
    void handleDocumentReload();
    Q_INVOKABLE void clearRectClip();
    Q_INVOKABLE void clearVectorClip();
    Q_INVOKABLE void toggleVectorClipInverse();

signals:
    void activeToolChanged();
    void visualStateChanged();
    void vectorClipModeChanged();
    void hoverCoordTextChanged();
    void dragEnded();

private:
    AssDialogue *activeLine() const;
    const AssStyle *activeStyle() const;
    void syncSelection();
    void refresh();
    void refreshPerspective();
    void onFileCommitted(int type, const AssDialogue *line);
    struct Target {
        AssDialogue *line;
        aegisub_qt::Vec2 position;
        aegisub_qt::Vec2 moveStart;
        aegisub_qt::Vec2 moveEnd;
        aegisub_qt::Vec2 origin;
        bool hasMove;
        bool hasOrigin;
    };
    std::vector<Target> selectedTargets() const;
    static std::string displacePosition(const Target &target, std::string_view text,
                                        double dx, double dy, bool translate);
    const AssStyle *styleFor(const AssDialogue &line) const;
    using TextUpdate = std::function<std::string(const Target &, std::string_view)>;
    void commitBatch(const char *description, bool amend, const TextUpdate &update);
    void commitVectorClip(const char *description, bool amend);
    std::pair<aegisub_qt::Vec2, aegisub_qt::Vec2> lineBaseExtents(const AssDialogue &line,
                                                                 const AssStyle *style) const;

    AssFile *file_;
    SubtitleGridModel *grid_model_;
    VideoViewModel *video_vm_;
    agi::signal::Connection commit_connection_;
    int active_tool_ = Standard;
    int play_res_x_ = 384, play_res_y_ = 288;
    bool has_active_line_ = false;
    double pos_x_ = 0, pos_y_ = 0;
    bool has_explicit_pos_ = false;
    double move_x1_ = 0, move_y1_ = 0, move_x2_ = 0, move_y2_ = 0;
    bool has_explicit_move_ = false;
    double rot_z_ = 0, rot_x_ = 0, rot_y_ = 0;
    double shear_x_ = 0, shear_y_ = 0;
    double org_x_ = 0, org_y_ = 0;
    bool has_explicit_org_ = false;
    double scale_x_ = 100, scale_y_ = 100;
    int clip_x1_ = 0, clip_y1_ = 0, clip_x2_ = 384, clip_y2_ = 288;
    bool has_rect_clip_ = false;
    aegisub_qt::VectorClipPath vector_clip_;
    int vector_clip_mode_ = VClipLine;
    double grid_z_scale_ = 1;
    double perspective_grid_scale_ = 1;
    aegisub_qt::PerspectiveParams perspective_;
    aegisub_qt::PerspectiveContext perspective_context_;
    std::array<aegisub_qt::Vec2, 4> perspective_quad_{};
    bool perspective_ready_ = false;

    QString hover_coord_text_;
    std::vector<Target> drag_targets_;
    aegisub_qt::PerspectiveParams drag_perspective_;
    bool dragging_ = false;
    bool committing_ = false;
    int drag_commit_id_ = -1;
};
