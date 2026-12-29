#ifndef PHOTOIMPORTER_H
#define PHOTOIMPORTER_H

#include "student.h"

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

struct UnmatchedPhotoCandidate
{
    Student student; // cohort, department, className, name, boarding, photoPath; gender empty
};

struct PhotoImportPlan
{
    QMap<int, QString> photoPaths;
    // 文件名后缀推断出的住宿信息。暂存花名册人员依靠此字段补全后转入正式库。
    QMap<int, QString> boardingByStudentId;
    // 未匹配到现有人员，但目录/文件名已补齐除性别外的全部字段，可经人脸查重后直接新增。
    QVector<UnmatchedPhotoCandidate> importableUnmatched;
    int imageFiles = 0;
    int matchedFiles = 0;
    int unmatchedFiles = 0;
    int ambiguousFiles = 0;
    int conflictingFiles = 0;
    int matchedClassFolders = 0;
    QString error;
    QStringList unmatchedExamples;
    QStringList unmatchedPhotoPaths;
    QMap<QString, QString> inferredCohorts;
    QMap<QString, QString> inferredClasses;
};

struct PhotoReviewResult
{
    QString directory;
    int copiedFiles = 0;
    int matchedCopiedFiles = 0;
    int unmatchedCopiedFiles = 0;
    int skippedFiles = 0;
    QString error;
};

struct PhotoPackageResult
{
    QString directory;
    int exported = 0;
    int skipped = 0;
    QString error;
};

struct ScannedPhoto
{
    QString photoPath;
    QString fileName;
    QString name;
    QString boarding;
    QString cohort;
    QString className;
    QString department;
    QString genderHint;
    bool boardingConflict = false;
    bool ambiguousHints = false;
};

struct PhotoFaceAnalysis
{
    QString photoPath;
    QString status;
    QString error;
    bool sameImage = false;
    int sameImageStudentId = 0;
    QString sameImageStudentName;
    QString sameImageStudentClass;
    QString sameImageStudentDept;
    QString sameImagePhotoPath;
    bool similarFace = false;
    int matchedStudentId = 0;
    QString matchedStudentName;
    QString matchedStudentClass;
    QString matchedStudentDept;
    QString matchedPhotoPath;
    double similarity = 0.0;
    QString batchDuplicateOf;
    QString batchDuplicateReason;
    double batchSimilarity = 0.0;
    QString predictedGender;
    double genderConfidence = 0.0;
};

enum class PhotoImportMode
{
    MatchAndAppend,
    MatchOnly,
    AppendOnly
};

enum class PhotoMatchCategory
{
    LinkExisting,
    AddNew,
    SameImage,
    SimilarFace,
    PendingReview
};

enum class PhotoReviewReason
{
    None,
    SameImageNameMatch,
    SimilarFaceNameMatch,
    SameImageNameMismatch,
    SimilarFaceNameMismatch,
    ExistingPhotoFaceMismatch,
    MultipleNameMatches,
    BatchDuplicate,
    IncompleteInfo,
    FaceDetectionIssue,
    MissingGender,
    HintConflict,
    ModeSkipped
};

struct PhotoMatchDecision
{
    ScannedPhoto scanned;
    PhotoFaceAnalysis analysis;
    PhotoMatchCategory category = PhotoMatchCategory::PendingReview;
    PhotoReviewReason reason = PhotoReviewReason::None;
    QString reasonText;
    bool autoSelected = false;
    int targetStudentId = 0; // positive = formal DB ID, negative = staging ID
    Student candidateStudent;
    Student conflictStudent;
    QVector<Student> ambiguousTargets;
};

QVector<ScannedPhoto> scanPhotosForImport(const QVector<Student> &students,
                                          const QStringList &rootDirectories,
                                          QString *error = nullptr);
QVector<PhotoMatchDecision> classifyPhotoImports(const QVector<Student> &students,
                                                 const QVector<ScannedPhoto> &scanned,
                                                 const QMap<QString, PhotoFaceAnalysis> &analyses,
                                                 bool faceAnalysisAvailable,
                                                 bool autoPredictGender,
                                                 PhotoImportMode mode = PhotoImportMode::MatchAndAppend);

struct PhotoRelocationResult
{
    QMap<int, QString> repairedPaths;
    int totalWithPhotos = 0;
    int validCount = 0;
    int brokenCount = 0;
    int stillMissingCount = 0;
};

PhotoRelocationResult relocateBrokenPhotoPaths(const QVector<Student> &students,
                                               const QString &oldPrefix,
                                               const QString &newRoot);

PhotoPackageResult exportPhotoPackage(const QVector<Student> &students, const QString &parentDirectory);

PhotoImportPlan buildPhotoImportPlan(const QVector<Student> &students,
                                     const QString &rootDirectory);
PhotoImportPlan buildPhotoImportPlan(const QVector<Student> &students,
                                     const QStringList &rootDirectories);
PhotoReviewResult createPhotoReviewDirectory(const QVector<Student> &students,
                                             const PhotoImportPlan &plan,
                                             const QString &cacheRoot);

#endif
