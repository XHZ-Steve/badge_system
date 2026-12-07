#include "photoimporter.h"

#include <QDir>
#include <QDirIterator>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>

#include <algorithm>

namespace {

bool isSupportedImage(const QFileInfo &file)
{
    static const QSet<QString> suffixes = {
        QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
        QStringLiteral("bmp"), QStringLiteral("webp")
    };
    return suffixes.contains(file.suffix().toLower());
}

QString matchedClass(const QString &directoryText, const QStringList &classes, bool *ambiguous)
{
    QString best;
    *ambiguous = false;
    for (const QString &className : classes) {
        if (!directoryText.contains(className, Qt::CaseInsensitive)) continue;
        if (className.size() > best.size()) {
            best = className;
            *ambiguous = false;
        } else if (className.size() == best.size() && className != best) {
            *ambiguous = true;
        }
    }
    return best;
}

QString normalizedCohort(QString value)
{
    value = value.trimmed();
    for (const QString &suffix : {QStringLiteral("级学生"), QStringLiteral("届"), QStringLiteral("级")}) {
        if (value.endsWith(suffix)) {
            value.chop(suffix.size());
            break;
        }
    }
    static const QRegularExpression fourDigitYear(QStringLiteral("^20([0-9]{2})$"));
    const auto match = fourDigitYear.match(value);
    return match.hasMatch() ? match.captured(1) : value;
}

QString matchedCohort(const QString &directoryText, const QStringList &cohorts, bool *ambiguous)
{
    QStringList tokens;
    const QRegularExpression tokenExpression(QStringLiteral("(^|[-_\\s/])([0-9]{2,4})(?=[^0-9]|$)"));
    auto tokenMatch = tokenExpression.globalMatch(directoryText);
    while (tokenMatch.hasNext()) {
        const QString token = normalizedCohort(tokenMatch.next().captured(2));
        if (!tokens.contains(token)) tokens.append(token);
    }
    QStringList knownMatches;
    for (const QString &token : tokens) {
        if (cohorts.contains(token) && !knownMatches.contains(token)) knownMatches.append(token);
    }
    if (knownMatches.size() == 1) {
        *ambiguous = false;
        return knownMatches.first();
    }
    *ambiguous = knownMatches.size() > 1 || tokens.size() > 1;
    return tokens.size() == 1 ? tokens.first() : QString();
}

void splitPhotoName(const QString &stem, QString *name, QString *boarding)
{
    *name = stem.trimmed();
    boarding->clear();
    for (const QString &value : {QStringLiteral("走读"), QStringLiteral("住宿")}) {
        const QString suffix = QStringLiteral("-") + value;
        if (name->endsWith(suffix)) {
            name->chop(suffix.size());
            *name = name->trimmed();
            *boarding = value;
            return;
        }
    }
}

QString boardingFromDirectory(const QString &directoryPath, bool *ambiguous)
{
    *ambiguous = false;
    QString result;
    const QString normalized = QDir::fromNativeSeparators(QDir::cleanPath(directoryPath));
    const QStringList parts = normalized.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString value = part.trimmed();
        if (value != QStringLiteral("住宿") && value != QStringLiteral("走读")) continue;
        if (!result.isEmpty() && result != value) {
            *ambiguous = true;
            return QString();
        }
        result = value;
    }
    return result;
}

QString safeFilePart(QString value)
{
    static const QRegularExpression invalid(QStringLiteral("[<>:\"/\\\\|?*]"));
    value = value.trimmed();
    value.replace(invalid, QStringLiteral("_"));
    while (value.endsWith(QLatin1Char('.')) || value.endsWith(QLatin1Char(' ')))
        value.chop(1);
    return value.isEmpty() ? QStringLiteral("未填写") : value;
}

} // namespace

PhotoImportPlan buildPhotoImportPlan(const QVector<Student> &students,
                                     const QString &rootDirectory)
{
    return buildPhotoImportPlan(students, QStringList{rootDirectory});
}

PhotoImportPlan buildPhotoImportPlan(const QVector<Student> &students,
                                     const QStringList &rootDirectories)
{
    PhotoImportPlan plan;
    QStringList validRoots;
    for (const QString &path : rootDirectories) {
        const QString clean = QDir::cleanPath(path);
        if (QDir(clean).exists() && !validRoots.contains(clean)) validRoots.append(clean);
    }
    if (validRoots.isEmpty()) {
        plan.error = QStringLiteral("选择的图片文件夹均不存在。");
        return plan;
    }

    QStringList classes;
    QStringList cohorts;
    for (const Student &student : students) {
        const QString className = student.className.trimmed();
        if (!className.isEmpty() && !classes.contains(className)) classes.append(className);
        const QString cohort = normalizedCohort(student.cohort);
        if (!cohort.isEmpty() && !cohorts.contains(cohort)) cohorts.append(cohort);
    }
    if (classes.isEmpty()) {
        plan.error = QStringLiteral("数据库中没有可用于匹配的班级。");
        return plan;
    }
    std::sort(classes.begin(), classes.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });

    QSet<QString> classFolders;
    QSet<QString> scannedFiles;
    for (const QString &rootDirectory : std::as_const(validRoots)) {
      const QDir root(rootDirectory);
      QDirIterator iterator(rootDirectory, QDir::Files | QDir::Readable,
                            QDirIterator::Subdirectories);
      while (iterator.hasNext()) {
        const QFileInfo file(iterator.next());
        if (!isSupportedImage(file)) continue;
        const QString absoluteFilePath = QDir::cleanPath(file.absoluteFilePath());
        if (scannedFiles.contains(absoluteFilePath)) continue;
        scannedFiles.insert(absoluteFilePath);
        ++plan.imageFiles;

        const QString relativeDirectory = root.relativeFilePath(file.absolutePath());
        const QString directoryMatchText = root.dirName() + QLatin1Char('/') + relativeDirectory;
        bool ambiguousCohort = false;
        bool ambiguousClass = false;
        static const QRegularExpression packageFolder(QStringLiteral("^([0-9]{2,4})届-(.+)$"));
        static const QRegularExpression cohortDirectory(QStringLiteral("^([0-9]{2,4})(?:届)?$"));
        const QFileInfo classDirectory(file.absolutePath());
        const auto standard = packageFolder.match(classDirectory.fileName());
        const auto nestedCohort = cohortDirectory.match(classDirectory.dir().dirName());
        const bool nested = nestedCohort.hasMatch() && classes.contains(classDirectory.fileName());
        const bool exact = nested || (standard.hasMatch() && classes.contains(standard.captured(2)));
        const QString cohort = exact ? normalizedCohort(nested ? nestedCohort.captured(1) : standard.captured(1))
                                     : matchedCohort(directoryMatchText, cohorts, &ambiguousCohort);
        const QString className = exact ? (nested ? classDirectory.fileName() : standard.captured(2))
                                        : matchedClass(directoryMatchText, classes, &ambiguousClass);
        if (!cohort.isEmpty()) plan.inferredCohorts.insert(file.absoluteFilePath(), cohort);
        if (!className.isEmpty()) plan.inferredClasses.insert(file.absoluteFilePath(), className);
        if (className.isEmpty() || ambiguousClass || ambiguousCohort) {
            if (ambiguousClass || ambiguousCohort) ++plan.ambiguousFiles;
            else ++plan.unmatchedFiles;
            plan.unmatchedPhotoPaths.append(file.absoluteFilePath());
            if (plan.unmatchedExamples.size() < 5)
                plan.unmatchedExamples.append(file.fileName());
            continue;
        }

        QString personName;
        QString boarding;
        splitPhotoName(file.completeBaseName(), &personName, &boarding);
        bool ambiguousBoardingFolder = false;
        const QString folderBoarding = exact && !boarding.isEmpty() ? QString()
            : boardingFromDirectory(file.absolutePath(), &ambiguousBoardingFolder);
        if (ambiguousBoardingFolder || (!boarding.isEmpty() && !folderBoarding.isEmpty()
                                         && boarding != folderBoarding)) {
            ++plan.conflictingFiles;
            plan.unmatchedPhotoPaths.append(file.absoluteFilePath());
            if (plan.unmatchedExamples.size() < 5)
                plan.unmatchedExamples.append(file.fileName());
            continue;
        }
        if (boarding.isEmpty()) boarding = folderBoarding;
        QVector<const Student *> candidates;
        for (const Student &student : students) {
            if (student.className.trimmed() != className || student.name.trimmed() != personName)
                continue;
            if (!cohort.isEmpty() && normalizedCohort(student.cohort) != cohort) continue;
            // 花名册暂存人员还没有住宿信息；图片文件名中的“住宿/走读”可用于补全。
            if (!boarding.isEmpty() && !student.boarding.trimmed().isEmpty()
                && student.boarding.trimmed() != boarding) continue;
            candidates.append(&student);
        }

        if (candidates.isEmpty()) {
            ++plan.unmatchedFiles;
            plan.unmatchedPhotoPaths.append(file.absoluteFilePath());
            if (plan.unmatchedExamples.size() < 5)
                plan.unmatchedExamples.append(file.fileName());
            continue;
        }

        bool conflict = false;
        for (const Student *student : candidates) {
            const auto existing = plan.photoPaths.constFind(student->id);
            if (existing != plan.photoPaths.cend() && existing.value() != file.absoluteFilePath()) {
                conflict = true;
                break;
            }
        }
        if (conflict) {
            ++plan.conflictingFiles;
            plan.unmatchedPhotoPaths.append(file.absoluteFilePath());
            continue;
        }

        for (const Student *student : candidates) {
            plan.photoPaths.insert(student->id, QDir::cleanPath(file.absoluteFilePath()));
            if (!boarding.isEmpty()) plan.boardingByStudentId.insert(student->id, boarding);
        }
        ++plan.matchedFiles;
        classFolders.insert(QDir::cleanPath(file.absolutePath()));
      }
    }
    plan.matchedClassFolders = classFolders.size();
    return plan;
}

PhotoPackageResult exportPhotoPackage(const QVector<Student> &students, const QString &parentDirectory)
{
    PhotoPackageResult result;
    const QDir parent(parentDirectory);
    QTemporaryDir stage(parent.filePath(QStringLiteral(".photo-package-XXXXXX")));
    if (!stage.isValid()) {
        result.error = QStringLiteral("无法在所选位置创建图片包。");
        return result;
    }

    const QString packageName = QStringLiteral("学生图片包-%1")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")));
    const QDir output(stage.filePath(packageName));
    QMap<QString, int> assignments;
    QSet<QString> claimed;
    static const QRegularExpression cohortFormat(QStringLiteral("^[0-9]{2,4}$"));
    static const QRegularExpression reservedFolder(
        QStringLiteral("^(?:CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])(?:\\.|$)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression invalidPart(QStringLiteral("[<>:\"/\\\\|?*\\x{0}-\\x{1F}]"));
    for (const Student &student : students) {
        const QFileInfo source(student.photoPath);
        if (student.photoPath.trimmed().isEmpty()) continue;
        const QString cohort = normalizedCohort(student.cohort);
        const QString className = student.className.trimmed();
        const QString name = student.name.trimmed();
        const QString boarding = student.boarding.trimmed();
        const QString stem = QStringLiteral("%1/%2/%3-%4").arg(cohort, className, name, boarding);
        const QString key = stem.toCaseFolded();
        if (!source.isFile() || !isSupportedImage(source) || !cohortFormat.match(cohort).hasMatch()
            || className.isEmpty() || name.isEmpty() || invalidPart.match(className).hasMatch()
            || invalidPart.match(name).hasMatch() || className.endsWith(QLatin1Char('.'))
            || reservedFolder.match(className).hasMatch()
            || (boarding != QStringLiteral("走读") && boarding != QStringLiteral("住宿"))
            || claimed.contains(key)) {
            ++result.skipped;
            continue;
        }
        const QString target = output.filePath(stem + QLatin1Char('.') + source.suffix().toLower());
        if (!QDir().mkpath(QFileInfo(target).absolutePath()) || !QFile::copy(source.absoluteFilePath(), target)) {
            result.error = QStringLiteral("无法复制图片：%1").arg(source.fileName());
            return result;
        }
        claimed.insert(key);
        assignments.insert(QDir::cleanPath(target), student.id);
    }

    if (!assignments.isEmpty()) {
        const PhotoImportPlan plan = buildPhotoImportPlan(students, output.absolutePath());
        QMap<QString, QList<int>> matches;
        for (auto it = plan.photoPaths.cbegin(); it != plan.photoPaths.cend(); ++it)
            matches[it.value()].append(it.key());
        for (auto it = assignments.cbegin(); it != assignments.cend(); ++it) {
            if (matches.value(it.key()) == QList<int>{it.value()}) {
                ++result.exported;
            } else {
                ++result.skipped;
                if (!QFile::remove(it.key())) {
                    result.error = QStringLiteral("无法清理有匹配歧义的图片。");
                    return result;
                }
                QDir().rmdir(QFileInfo(it.key()).absolutePath());
            }
        }
    }
    if (!result.exported) {
        result.error = QStringLiteral("没有可按标准格式导出的照片。");
        return result;
    }
    const QString destination = parent.absoluteFilePath(packageName);
    if (!QDir().rename(output.absolutePath(), destination)) {
        result.error = QStringLiteral("无法保存图片包，请检查目录权限或重试。");
        return result;
    }
    result.directory = destination;
    return result;
}

PhotoReviewResult createPhotoReviewDirectory(const QVector<Student> &students,
                                             const PhotoImportPlan &plan,
                                             const QString &cacheRoot)
{
    PhotoReviewResult result;
    if (cacheRoot.trimmed().isEmpty()) {
        result.error = QStringLiteral("系统缓存目录不可用。");
        return result;
    }

    QMap<int, Student> studentsById;
    for (const Student &student : students) studentsById.insert(student.id, student);

    QDir cache(cacheRoot);
    if (!cache.mkpath(QStringLiteral("."))) {
        result.error = QStringLiteral("无法创建系统缓存目录：%1").arg(cacheRoot);
        return result;
    }
    const QString folderName = QStringLiteral("图片导入-%1")
                                   .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")));
    if (!cache.mkpath(folderName)) {
        result.error = QStringLiteral("无法创建图片查看目录。");
        return result;
    }
    result.directory = cache.filePath(folderName);
    QDir output(result.directory);
    if (!output.mkpath(QStringLiteral("已匹配")) || !output.mkpath(QStringLiteral("未匹配"))) {
        result.error = QStringLiteral("无法创建“已匹配/未匹配”缓存目录。");
        return result;
    }
    QDir matchedOutput(output.filePath(QStringLiteral("已匹配")));
    QDir unmatchedOutput(output.filePath(QStringLiteral("未匹配")));

    for (auto it = plan.photoPaths.cbegin(); it != plan.photoPaths.cend(); ++it) {
        const auto studentIt = studentsById.constFind(it.key());
        const QFileInfo source(it.value());
        if (studentIt == studentsById.cend() || !source.exists() || !source.isFile()) {
            ++result.skippedFiles;
            continue;
        }
        const Student &student = studentIt.value();
        const QString baseName = QStringLiteral("%1届-%2-%3-%4")
                                     .arg(safeFilePart(normalizedCohort(student.cohort)),
                                          safeFilePart(student.className),
                                          safeFilePart(student.name),
                                          safeFilePart(student.boarding));
        const QString targetName = baseName + QLatin1Char('.') + source.suffix().toLower();
        const QString targetPath = matchedOutput.filePath(targetName);
        if (QFileInfo::exists(targetPath)) continue;
        if (QFile::copy(source.absoluteFilePath(), targetPath)) {
            ++result.copiedFiles;
            ++result.matchedCopiedFiles;
        }
        else ++result.skippedFiles;
    }

    for (const QString &sourcePath : plan.unmatchedPhotoPaths) {
        const QFileInfo source(sourcePath);
        if (!source.exists() || !source.isFile()) {
            ++result.skippedFiles;
            continue;
        }
        const QString cohort = plan.inferredCohorts.value(source.absoluteFilePath(), QStringLiteral("未知"));
        const QString className = plan.inferredClasses.value(source.absoluteFilePath(), QStringLiteral("未识别班级"));
        const QString targetName = QStringLiteral("%1届-%2-%3")
                                       .arg(safeFilePart(cohort), safeFilePart(className), source.fileName());
        const QString targetPath = unmatchedOutput.filePath(targetName);
        if (QFileInfo::exists(targetPath)) continue;
        if (QFile::copy(source.absoluteFilePath(), targetPath)) {
            ++result.copiedFiles;
            ++result.unmatchedCopiedFiles;
        } else {
            ++result.skippedFiles;
        }
    }
    if (result.copiedFiles == 0)
        result.error = QStringLiteral("没有可复制到缓存目录的图片。");
    return result;
}
