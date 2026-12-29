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

QString inferDepartment(const QString &cohort,
                        const QString &className,
                        const QString &directoryMatchText,
                        const QMap<QString, QSet<QString>> &deptsByCohortClass,
                        const QMap<QString, QSet<QString>> &deptsByClass,
                        const QStringList &knownDepartments)
{
    const QStringList parts = QDir::fromNativeSeparators(directoryMatchText)
                                  .split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QSet<QString> matchedKnown;
    for (const QString &rawPart : parts) {
        const QString part = rawPart.trimmed();
        if (part.isEmpty() || part == QStringLiteral("住宿") || part == QStringLiteral("走读")
            || part == className) {
            continue;
        }
        for (const QString &dept : knownDepartments) {
            if (part.compare(dept, Qt::CaseInsensitive) == 0) {
                matchedKnown.insert(dept);
                break;
            }
        }
    }
    if (matchedKnown.size() == 1) return *matchedKnown.cbegin();
    if (matchedKnown.size() > 1) return QString();

    if (!cohort.isEmpty() && !className.isEmpty()) {
        const QSet<QString> byBoth = deptsByCohortClass.value(cohort + QChar(0x1f) + className);
        if (byBoth.size() == 1) return *byBoth.cbegin();
    }
    if (!className.isEmpty()) {
        const QSet<QString> byClass = deptsByClass.value(className);
        if (byClass.size() == 1) return *byClass.cbegin();
    }

    QSet<QString> heuristicDepts;
    for (const QString &rawPart : parts) {
        const QString part = rawPart.trimmed();
        if (part.size() < 3 || part == className
            || part == QStringLiteral("住宿") || part == QStringLiteral("走读")) {
            continue;
        }
        if (part.endsWith(QStringLiteral("专业部")) || part.endsWith(QStringLiteral("部"))
            || part.endsWith(QStringLiteral("系")) || part.endsWith(QStringLiteral("学院"))) {
            heuristicDepts.insert(part);
        }
    }
    if (heuristicDepts.size() == 1) return *heuristicDepts.cbegin();
    return QString();
}

QString leadingCohortFromClass(const QString &className)
{
    static const QRegularExpression pattern(QStringLiteral("^([0-9]{2})"));
    const auto match = pattern.match(className.trimmed());
    return match.hasMatch() ? match.captured(1) : QString();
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
    QStringList knownDepartments;
    QMap<QString, QSet<QString>> deptsByCohortClass;
    QMap<QString, QSet<QString>> deptsByClass;
    for (const Student &student : students) {
        const QString className = student.className.trimmed();
        const QString cohort = normalizedCohort(student.cohort);
        const QString dept = student.department.trimmed();
        if (!className.isEmpty() && !classes.contains(className)) classes.append(className);
        if (!cohort.isEmpty() && !cohorts.contains(cohort)) cohorts.append(cohort);
        if (!dept.isEmpty()) {
            if (!knownDepartments.contains(dept)) knownDepartments.append(dept);
            if (!className.isEmpty()) {
                deptsByClass[className].insert(dept);
                if (!cohort.isEmpty())
                    deptsByCohortClass[cohort + QChar(0x1f) + className].insert(dept);
            }
        }
    }
    std::sort(classes.begin(), classes.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });
    std::sort(knownDepartments.begin(), knownDepartments.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });

    QSet<QString> classFolders;
    QSet<QString> scannedFiles;
    QVector<UnmatchedPhotoCandidate> pendingUnmatched;
    QVector<QString> pendingUnmatchedKeys;
    QMap<QString, int> unmatchedKeyToIndex;
    QSet<QString> conflictingUnmatchedKeys;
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
        static const QRegularExpression newClassPattern(QStringLiteral("^(?:[0-9]+-)*([0-9]{2})([^0-9/\\\\].+)$"));
        const QFileInfo classDirectory(file.absolutePath());
        const auto standard = packageFolder.match(classDirectory.fileName());
        const auto nestedCohort = cohortDirectory.match(classDirectory.dir().dirName());
        const bool nested = nestedCohort.hasMatch() && classes.contains(classDirectory.fileName());
        const bool exact = nested || (standard.hasMatch() && classes.contains(standard.captured(2)));
        QString cohort = exact ? normalizedCohort(nested ? nestedCohort.captured(1) : standard.captured(1))
                               : matchedCohort(directoryMatchText, cohorts, &ambiguousCohort);
        QString className = exact ? (nested ? classDirectory.fileName() : standard.captured(2))
                                  : matchedClass(directoryMatchText, classes, &ambiguousClass);
        QString ancestorDeptText = directoryMatchText;
        if (className.isEmpty() && !ambiguousClass) {
            QFileInfo candidateClassDir = classDirectory;
            QString trimmedDirName = candidateClassDir.fileName().trimmed();
            if (trimmedDirName == QStringLiteral("住宿") || trimmedDirName == QStringLiteral("走读")) {
                candidateClassDir = QFileInfo(candidateClassDir.absolutePath());
                trimmedDirName = candidateClassDir.fileName().trimmed();
            }
            const auto pkgMatch = packageFolder.match(trimmedDirName);
            const auto parentCohortMatch = cohortDirectory.match(candidateClassDir.dir().dirName());
            const auto newClassMatch = newClassPattern.match(trimmedDirName);
            // Strip the candidate class directory itself from department inference text.
            QStringList relParts = QDir::fromNativeSeparators(directoryMatchText)
                                       .split(QLatin1Char('/'), Qt::SkipEmptyParts);
            for (int i = relParts.size() - 1; i >= 0; --i) {
                const QString part = relParts.at(i).trimmed();
                if (part == QStringLiteral("住宿") || part == QStringLiteral("走读") || part == QStringLiteral(".")) {
                    relParts.removeAt(i);
                    continue;
                }
                if (part == trimmedDirName) {
                    relParts.removeAt(i);
                    break;
                }
            }
            const QString withoutClassDir = relParts.join(QLatin1Char('/'));
            if (pkgMatch.hasMatch()) {
                cohort = normalizedCohort(pkgMatch.captured(1));
                className = pkgMatch.captured(2).trimmed();
                ambiguousCohort = false;
                ancestorDeptText = withoutClassDir;
            } else if (parentCohortMatch.hasMatch() && !trimmedDirName.isEmpty()
                       && trimmedDirName != QStringLiteral(".")) {
                cohort = normalizedCohort(parentCohortMatch.captured(1));
                className = trimmedDirName;
                ambiguousCohort = false;
                ancestorDeptText = withoutClassDir;
            } else if (newClassMatch.hasMatch()) {
                const QString inferredDept = inferDepartment(
                    normalizedCohort(newClassMatch.captured(1)),
                    newClassMatch.captured(1) + newClassMatch.captured(2).trimmed(),
                    withoutClassDir,
                    deptsByCohortClass, deptsByClass, knownDepartments);
                if (!inferredDept.isEmpty()) {
                    cohort = normalizedCohort(newClassMatch.captured(1));
                    className = newClassMatch.captured(1) + newClassMatch.captured(2).trimmed();
                    ambiguousCohort = false;
                    ancestorDeptText = withoutClassDir;
                }
            }
        }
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
            const QString effectiveCohort = !cohort.isEmpty() ? cohort : leadingCohortFromClass(className);
            const QString department = inferDepartment(
                effectiveCohort, className, ancestorDeptText,
                deptsByCohortClass, deptsByClass, knownDepartments);
            const bool completeExceptGender =
                !effectiveCohort.isEmpty()
                && !department.isEmpty()
                && !className.isEmpty()
                && !personName.isEmpty()
                && (boarding == QStringLiteral("走读") || boarding == QStringLiteral("住宿"));
            if (completeExceptGender) {
                const QString unmatchedKey = effectiveCohort + QChar(0x1f) + className
                                             + QChar(0x1f) + personName;
                if (conflictingUnmatchedKeys.contains(unmatchedKey)) {
                    ++plan.conflictingFiles;
                } else if (unmatchedKeyToIndex.contains(unmatchedKey)) {
                    conflictingUnmatchedKeys.insert(unmatchedKey);
                    if (plan.unmatchedFiles > 0) --plan.unmatchedFiles;
                    plan.conflictingFiles += 2;
                } else {
                    UnmatchedPhotoCandidate candidate;
                    candidate.student.cohort = effectiveCohort;
                    candidate.student.department = department;
                    candidate.student.className = className;
                    candidate.student.name = personName;
                    candidate.student.boarding = boarding;
                    candidate.student.photoPath = absoluteFilePath;
                    unmatchedKeyToIndex.insert(unmatchedKey, pendingUnmatched.size());
                    pendingUnmatched.append(candidate);
                    pendingUnmatchedKeys.append(unmatchedKey);
                    ++plan.unmatchedFiles;
                }
            } else {
                ++plan.unmatchedFiles;
            }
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
    for (int i = 0; i < pendingUnmatched.size(); ++i) {
        if (!conflictingUnmatchedKeys.contains(pendingUnmatchedKeys.at(i)))
            plan.importableUnmatched.append(pendingUnmatched.at(i));
    }
    plan.matchedClassFolders = classFolders.size();
    if (classes.isEmpty() && plan.photoPaths.isEmpty() && plan.importableUnmatched.isEmpty())
        plan.error = QStringLiteral("数据库中没有可用于匹配的班级。");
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

namespace {

QString stripCohortPrefix(QString className, const QString &cohort)
{
    className = className.trimmed();
    const QString normCohort = normalizedCohort(cohort);
    if (!normCohort.isEmpty() && className.startsWith(normCohort))
        className.remove(0, normCohort.size());
    return className.trimmed();
}

void splitPhotoStemTokens(const QString &stem, QString *name, QString *boarding, QString *gender)
{
    *name = stem.trimmed();
    boarding->clear();
    gender->clear();
    // Repeatedly peel trailing -走读/-住宿/-男/-女 suffixes in any order.
    bool peeled = true;
    while (peeled) {
        peeled = false;
        for (const QString &b : {QStringLiteral("走读"), QStringLiteral("住宿")}) {
            const QString suffix = QStringLiteral("-") + b;
            if (boarding->isEmpty() && name->endsWith(suffix)) {
                name->chop(suffix.size());
                *name = name->trimmed();
                *boarding = b;
                peeled = true;
                break;
            }
        }
        if (peeled) continue;
        for (const QString &g : {QStringLiteral("男"), QStringLiteral("女")}) {
            const QString suffix = QStringLiteral("-") + g;
            if (gender->isEmpty() && name->endsWith(suffix)) {
                name->chop(suffix.size());
                *name = name->trimmed();
                *gender = g;
                peeled = true;
                break;
            }
        }
    }
}

bool classNamesEquivalent(const QString &a, const QString &b,
                          const QString &cohortA, const QString &cohortB)
{
    const QString ca = a.trimmed();
    const QString cb = b.trimmed();
    if (ca.isEmpty() || cb.isEmpty()) return false;
    if (ca.compare(cb, Qt::CaseInsensitive) == 0) return true;
    const QString sa = stripCohortPrefix(ca, cohortA);
    const QString sb = stripCohortPrefix(cb, cohortB);
    return !sa.isEmpty() && !sb.isEmpty() && sa.compare(sb, Qt::CaseInsensitive) == 0;
}

} // namespace

QVector<ScannedPhoto> scanPhotosForImport(const QVector<Student> &students,
                                          const QStringList &rootDirectories,
                                          QString *error)
{
    if (error) error->clear();
    QVector<ScannedPhoto> result;
    QStringList validRoots;
    for (const QString &path : rootDirectories) {
        const QString clean = QDir::cleanPath(path);
        if (QDir(clean).exists() && !validRoots.contains(clean)) validRoots.append(clean);
    }
    if (validRoots.isEmpty()) {
        if (error) *error = QStringLiteral("选择的图片文件夹均不存在。");
        return result;
    }

    QStringList classes;
    QStringList cohorts;
    QStringList knownDepartments;
    QMap<QString, QSet<QString>> deptsByCohortClass;
    QMap<QString, QSet<QString>> deptsByClass;
    for (const Student &student : students) {
        const QString className = student.className.trimmed();
        const QString cohort = normalizedCohort(student.cohort);
        const QString dept = student.department.trimmed();
        if (!className.isEmpty() && !classes.contains(className)) classes.append(className);
        if (!cohort.isEmpty() && !cohorts.contains(cohort)) cohorts.append(cohort);
        if (!dept.isEmpty()) {
            if (!knownDepartments.contains(dept)) knownDepartments.append(dept);
            if (!className.isEmpty()) {
                deptsByClass[className].insert(dept);
                if (!cohort.isEmpty())
                    deptsByCohortClass[cohort + QChar(0x1f) + className].insert(dept);
            }
        }
    }
    std::sort(classes.begin(), classes.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });
    std::sort(knownDepartments.begin(), knownDepartments.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });

    static const QRegularExpression packageFolder(QStringLiteral("^([0-9]{2,4})届-(.+)$"));
    static const QRegularExpression cohortDirectory(QStringLiteral("^([0-9]{2,4})(?:届)?$"));
    static const QRegularExpression newClassPattern(QStringLiteral("^(?:[0-9]+-)*([0-9]{2})([^0-9/\\\\].+)$"));

    QSet<QString> scannedFiles;
    for (const QString &rootDirectory : std::as_const(validRoots)) {
        const QDir root(rootDirectory);
        QDirIterator iterator(rootDirectory, QDir::Files | QDir::Readable,
                              QDirIterator::Subdirectories);
        while (iterator.hasNext()) {
            const QFileInfo file(iterator.next());
            if (!isSupportedImage(file)) continue;
            const QString cleanPath = QDir::cleanPath(file.absoluteFilePath());
            if (scannedFiles.contains(cleanPath)) continue;
            scannedFiles.insert(cleanPath);

            ScannedPhoto photo;
            photo.photoPath = cleanPath;
            photo.fileName = file.fileName();
            splitPhotoStemTokens(file.completeBaseName(), &photo.name, &photo.boarding, &photo.genderHint);

            const QString relativeDirectory = root.relativeFilePath(file.absolutePath());
            const QString directoryMatchText = root.dirName() + QLatin1Char('/') + relativeDirectory;

            bool ambiguousBoardingFolder = false;
            const QString folderBoarding = boardingFromDirectory(file.absolutePath(), &ambiguousBoardingFolder);
            if (ambiguousBoardingFolder) {
                photo.boardingConflict = true;
            } else if (!photo.boarding.isEmpty() && !folderBoarding.isEmpty()
                       && photo.boarding != folderBoarding) {
                photo.boardingConflict = true;
            } else if (photo.boarding.isEmpty()) {
                photo.boarding = folderBoarding;
            }

            // Optional cohort / class hints — never discard a photo when missing.
            bool ambiguousCohort = false;
            bool ambiguousClass = false;
            const QFileInfo classDirectory(file.absolutePath());
            const auto standard = packageFolder.match(classDirectory.fileName());
            const auto nestedCohort = cohortDirectory.match(classDirectory.dir().dirName());
            const bool nested = nestedCohort.hasMatch() && classes.contains(classDirectory.fileName());
            const bool exact = nested || (standard.hasMatch() && classes.contains(standard.captured(2)));
            QString cohort = exact ? normalizedCohort(nested ? nestedCohort.captured(1) : standard.captured(1))
                                   : matchedCohort(directoryMatchText, cohorts, &ambiguousCohort);
            QString className = exact ? (nested ? classDirectory.fileName() : standard.captured(2))
                                      : matchedClass(directoryMatchText, classes, &ambiguousClass);
            QString ancestorDeptText = directoryMatchText;

            if (className.isEmpty() && !ambiguousClass) {
                QFileInfo candidateClassDir = classDirectory;
                QString trimmedDirName = candidateClassDir.fileName().trimmed();
                if (trimmedDirName == QStringLiteral("住宿") || trimmedDirName == QStringLiteral("走读")) {
                    candidateClassDir = QFileInfo(candidateClassDir.absolutePath());
                    trimmedDirName = candidateClassDir.fileName().trimmed();
                }
                QStringList relParts = QDir::fromNativeSeparators(directoryMatchText)
                                           .split(QLatin1Char('/'), Qt::SkipEmptyParts);
                for (int i = relParts.size() - 1; i >= 0; --i) {
                    const QString part = relParts.at(i).trimmed();
                    if (part == QStringLiteral("住宿") || part == QStringLiteral("走读") || part == QStringLiteral(".")) {
                        relParts.removeAt(i);
                        continue;
                    }
                    if (part == trimmedDirName) {
                        relParts.removeAt(i);
                        break;
                    }
                }
                const QString withoutClassDir = relParts.join(QLatin1Char('/'));
                const auto pkgMatch = packageFolder.match(trimmedDirName);
                const auto parentCohortMatch = cohortDirectory.match(candidateClassDir.dir().dirName());
                const auto newClassMatch = newClassPattern.match(trimmedDirName);
                if (pkgMatch.hasMatch()) {
                    cohort = normalizedCohort(pkgMatch.captured(1));
                    className = pkgMatch.captured(2).trimmed();
                    ambiguousCohort = false;
                    ancestorDeptText = withoutClassDir;
                } else if (parentCohortMatch.hasMatch() && !trimmedDirName.isEmpty()
                           && trimmedDirName != QStringLiteral(".")) {
                    cohort = normalizedCohort(parentCohortMatch.captured(1));
                    className = trimmedDirName;
                    ambiguousCohort = false;
                    ancestorDeptText = withoutClassDir;
                } else if (newClassMatch.hasMatch()) {
                    const QString parsedCohort = normalizedCohort(newClassMatch.captured(1));
                    const QString parsedClass = newClassMatch.captured(1) + newClassMatch.captured(2).trimmed();
                    const QString inferredDept = inferDepartment(
                        parsedCohort, parsedClass, withoutClassDir,
                        deptsByCohortClass, deptsByClass, knownDepartments);
                    if (!inferredDept.isEmpty() || !parsedClass.isEmpty()) {
                        cohort = parsedCohort;
                        className = parsedClass;
                        ambiguousCohort = false;
                        ancestorDeptText = withoutClassDir;
                    }
                }
            }

            if (ambiguousClass || ambiguousCohort)
                photo.ambiguousHints = true;
            if (cohort.isEmpty() && !className.isEmpty())
                cohort = leadingCohortFromClass(className);
            photo.cohort = cohort;
            photo.className = className;
            photo.department = inferDepartment(
                photo.cohort, photo.className, ancestorDeptText,
                deptsByCohortClass, deptsByClass, knownDepartments);
            result.append(photo);
        }
    }

    if (result.isEmpty() && error)
        *error = QStringLiteral("所选文件夹中没有找到支持的图片文件（jpg/jpeg/png/bmp/webp）。");
    return result;
}

QVector<PhotoMatchDecision> classifyPhotoImports(const QVector<Student> &students,
                                                 const QVector<ScannedPhoto> &scanned,
                                                 const QMap<QString, PhotoFaceAnalysis> &analyses,
                                                 bool faceAnalysisAvailable,
                                                 bool autoPredictGender,
                                                 PhotoImportMode mode)
{
    QVector<PhotoMatchDecision> decisions;
    decisions.reserve(scanned.size());

    QMap<int, Student> studentsById;
    for (const Student &s : students)
        studentsById.insert(s.id, s);

    QMap<QString, QString> nameByPath;
    for (const ScannedPhoto &p : scanned)
        nameByPath.insert(QDir::cleanPath(p.photoPath), p.name);

    QMap<int, int> claimedTargetToIdx;
    QMap<QString, int> newIdentityToIdx;

    auto fillCandidateFromPhoto = [](const ScannedPhoto &p, const QString &gender) {
        Student s;
        s.cohort = p.cohort;
        s.department = p.department;
        s.className = p.className;
        s.name = p.name;
        s.gender = gender;
        s.boarding = p.boarding;
        s.photoPath = p.photoPath;
        return s;
    };

    for (const ScannedPhoto &p : scanned) {
        PhotoMatchDecision d;
        d.scanned = p;
        const QString cleanPath = QDir::cleanPath(p.photoPath);
        const PhotoFaceAnalysis a = analyses.value(cleanPath);
        d.analysis = a;

        const QString resolvedGender = !p.genderHint.isEmpty()
            ? p.genderHint
            : (autoPredictGender ? a.predictedGender : QString());
        d.candidateStudent = fillCandidateFromPhoto(p, resolvedGender);

        // 1) Same image or similar face hit in DB -> always PendingReview (check name match!)
        const bool hasSameImgHit = a.sameImage && a.sameImageStudentId > 0;
        const bool hasSimFaceHit = a.similarFace && a.matchedStudentId > 0;
        if (hasSameImgHit || hasSimFaceHit) {
            const int hitId = hasSameImgHit ? a.sameImageStudentId : a.matchedStudentId;
            const QString hitName = (hasSameImgHit ? a.sameImageStudentName : a.matchedStudentName).trimmed();
            const QString hitClass = hasSameImgHit ? a.sameImageStudentClass : a.matchedStudentClass;
            const QString hitDept = hasSameImgHit ? a.sameImageStudentDept : a.matchedStudentDept;
            const QString hitPhoto = hasSameImgHit ? a.sameImagePhotoPath : a.matchedPhotoPath;

            d.conflictStudent = studentsById.value(hitId);
            if (d.conflictStudent.id == 0) {
                d.conflictStudent.id = hitId;
                d.conflictStudent.name = hitName;
                d.conflictStudent.className = hitClass;
                d.conflictStudent.department = hitDept;
                d.conflictStudent.photoPath = hitPhoto;
            }
            d.targetStudentId = hitId;
            d.category = hasSameImgHit ? PhotoMatchCategory::SameImage
                                       : PhotoMatchCategory::SimilarFace;
            d.autoSelected = false;

            const bool nameMatches = !p.name.trimmed().isEmpty() && p.name.trimmed() == hitName;
            if (hasSameImgHit) {
                if (nameMatches) {
                    d.reason = PhotoReviewReason::SameImageNameMatch;
                    d.reasonText = QStringLiteral("相同图片且姓名一致，已自动跳过");
                } else {
                    d.reason = PhotoReviewReason::SameImageNameMismatch;
                    d.reasonText = QStringLiteral("相同图片但姓名不符：待导入「%1」≠ 库中「%2」")
                                       .arg(p.name.isEmpty() ? QStringLiteral("未识别") : p.name, hitName);
                }
            } else {
                const int pct = qRound(a.similarity * 100.0);
                if (nameMatches) {
                    d.reason = PhotoReviewReason::SimilarFaceNameMatch;
                    d.reasonText = QStringLiteral("相似人脸 (%1%) 且姓名一致，已自动跳过").arg(pct);
                } else {
                    d.reason = PhotoReviewReason::SimilarFaceNameMismatch;
                    d.reasonText = QStringLiteral("相似人脸 (%1%) 但姓名不符：待导入「%2」≠ 库中「%3」")
                                       .arg(pct)
                                       .arg(p.name.isEmpty() ? QStringLiteral("未识别") : p.name, hitName);
                }
            }
            decisions.append(d);
            continue;
        }

        // 2) Boarding hint conflict
        if (p.boardingConflict) {
            d.category = PhotoMatchCategory::PendingReview;
            d.reason = PhotoReviewReason::HintConflict;
            d.reasonText = QStringLiteral("文件名与目录的走读/住宿冲突");
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }

        // 3) Batch-internal duplicate (exact image or similar face)
        if (!a.batchDuplicateOf.isEmpty()) {
            const QString dupName = nameByPath.value(QDir::cleanPath(a.batchDuplicateOf));
            const QString dupLabel = dupName.isEmpty()
                ? QFileInfo(a.batchDuplicateOf).fileName()
                : dupName;
            d.reason = PhotoReviewReason::BatchDuplicate;
            if (a.batchDuplicateReason == QStringLiteral("same_image")) {
                d.category = PhotoMatchCategory::SameImage;
                d.reasonText = QStringLiteral("批次内重复图片（与「%1」相同）").arg(dupLabel);
            } else {
                d.category = PhotoMatchCategory::SimilarFace;
                d.reasonText = QStringLiteral("批次内相似人脸 (%1%，与「%2」相似)")
                                   .arg(qRound(a.batchSimilarity * 100.0))
                                   .arg(dupLabel);
            }
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }

        // 4) Match existing DB/staging student by name (+ optional path hints)
        QVector<Student> nameMatches;
        if (!p.name.trimmed().isEmpty()) {
            for (const Student &s : students) {
                if (s.name.trimmed() != p.name.trimmed()) continue;
                if (!p.cohort.isEmpty() && !s.cohort.trimmed().isEmpty()
                    && normalizedCohort(s.cohort) != normalizedCohort(p.cohort)) continue;
                if (!p.className.isEmpty() && !s.className.trimmed().isEmpty()
                    && !classNamesEquivalent(s.className, p.className, s.cohort, p.cohort)) continue;
                if (!p.department.isEmpty() && !s.department.trimmed().isEmpty()
                    && s.department.trimmed().compare(p.department.trimmed(), Qt::CaseInsensitive) != 0) continue;
                if (!p.boarding.isEmpty() && !s.boarding.trimmed().isEmpty()
                    && s.boarding.trimmed() != p.boarding) continue;
                nameMatches.append(s);
            }
        }

        if (nameMatches.size() == 1) {
            const Student target = nameMatches.first();
            d.targetStudentId = target.id;
            const bool existingHasValidPhoto = !target.photoPath.trimmed().isEmpty()
                                               && QFileInfo::exists(target.photoPath);
            if (existingHasValidPhoto) {
                d.category = PhotoMatchCategory::SimilarFace;
                d.reason = PhotoReviewReason::ExistingPhotoFaceMismatch;
                d.reasonText = QStringLiteral("库中已有照片且人脸不符或未通过比对");
                d.conflictStudent = target;
                d.autoSelected = false;
                decisions.append(d);
                continue;
            }
            if (mode == PhotoImportMode::AppendOnly) {
                d.category = PhotoMatchCategory::PendingReview;
                d.reason = PhotoReviewReason::ModeSkipped;
                d.reasonText = QStringLiteral("库中已有人员「%1 %2」（仅追加模式已跳过）")
                                   .arg(target.className, target.name);
                d.conflictStudent = target;
                d.autoSelected = false;
                decisions.append(d);
                continue;
            }
            const int idx = decisions.size();
            if (claimedTargetToIdx.contains(target.id)) {
                const int prevIdx = claimedTargetToIdx.value(target.id);
                PhotoMatchDecision &prev = decisions[prevIdx];
                if (prev.category == PhotoMatchCategory::LinkExisting) {
                    prev.category = PhotoMatchCategory::PendingReview;
                    prev.reason = PhotoReviewReason::BatchDuplicate;
                    prev.reasonText = QStringLiteral("多张照片匹配到同一人员「%1」").arg(target.name);
                    prev.autoSelected = false;
                    prev.conflictStudent = target;
                }
                d.category = PhotoMatchCategory::PendingReview;
                d.reason = PhotoReviewReason::BatchDuplicate;
                d.reasonText = QStringLiteral("多张照片匹配到同一人员「%1」").arg(target.name);
                d.autoSelected = false;
                d.conflictStudent = target;
                decisions.append(d);
                continue;
            }
            claimedTargetToIdx.insert(target.id, idx);
            Student linked = target;
            linked.photoPath = p.photoPath;
            if (linked.boarding.trimmed().isEmpty() && !p.boarding.isEmpty())
                linked.boarding = p.boarding;
            d.candidateStudent = linked;
            d.category = PhotoMatchCategory::LinkExisting;
            d.reason = PhotoReviewReason::None;
            d.reasonText.clear();
            d.autoSelected = true;
            decisions.append(d);
            continue;
        }
        if (nameMatches.size() > 1) {
            d.category = PhotoMatchCategory::PendingReview;
            d.reason = PhotoReviewReason::MultipleNameMatches;
            d.reasonText = QStringLiteral("命中 %1 名同名人员，请人工指定").arg(nameMatches.size());
            d.ambiguousTargets = nameMatches;
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }

        // 5) New student candidate
        if (mode == PhotoImportMode::MatchOnly) {
            d.category = PhotoMatchCategory::PendingReview;
            d.reason = PhotoReviewReason::ModeSkipped;
            d.reasonText = QStringLiteral("库中未找到对应人员（仅匹配模式已跳过）");
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }
        QStringList missing;
        if (p.name.trimmed().isEmpty()) missing << QStringLiteral("姓名");
        if (p.cohort.trimmed().isEmpty()) missing << QStringLiteral("届数");
        if (p.department.trimmed().isEmpty()) missing << QStringLiteral("专业部");
        if (p.className.trimmed().isEmpty()) missing << QStringLiteral("班级");
        if (p.boarding != QStringLiteral("走读") && p.boarding != QStringLiteral("住宿"))
            missing << QStringLiteral("走读/住宿");
        if (!missing.isEmpty()) {
            d.category = PhotoMatchCategory::PendingReview;
            d.reason = PhotoReviewReason::IncompleteInfo;
            d.reasonText = QStringLiteral("缺少字段：%1").arg(missing.join(QStringLiteral("、")));
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }

        const QString newKey = normalizedCohort(p.cohort) + QChar(0x1f)
                               + stripCohortPrefix(p.className, p.cohort) + QChar(0x1f)
                               + p.name.trimmed();
        if (newIdentityToIdx.contains(newKey)) {
            const int prevIdx = newIdentityToIdx.value(newKey);
            PhotoMatchDecision &prev = decisions[prevIdx];
            if (prev.category == PhotoMatchCategory::AddNew) {
                prev.category = PhotoMatchCategory::PendingReview;
                prev.reason = PhotoReviewReason::HintConflict;
                prev.reasonText = QStringLiteral("批次内同班同名冲突");
                prev.autoSelected = false;
            }
            d.category = PhotoMatchCategory::PendingReview;
            d.reason = PhotoReviewReason::HintConflict;
            d.reasonText = QStringLiteral("批次内同班同名冲突");
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }
        newIdentityToIdx.insert(newKey, decisions.size());

        if (!faceAnalysisAvailable) {
            d.category = PhotoMatchCategory::PendingReview;
            d.reason = PhotoReviewReason::FaceDetectionIssue;
            d.reasonText = QStringLiteral("未执行人脸查重与性别识别，请人工核对");
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }
        if (a.status != QStringLiteral("ok")) {
            d.category = PhotoMatchCategory::PendingReview;
            d.reason = PhotoReviewReason::FaceDetectionIssue;
            d.reasonText = a.error.isEmpty() ? QStringLiteral("人脸检测异常") : a.error;
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }
        if (autoPredictGender && resolvedGender.isEmpty()) {
            d.category = PhotoMatchCategory::PendingReview;
            d.reason = PhotoReviewReason::MissingGender;
            d.reasonText = QStringLiteral("未能自动推测性别");
            d.autoSelected = false;
            decisions.append(d);
            continue;
        }

        d.category = PhotoMatchCategory::AddNew;
        d.reason = PhotoReviewReason::None;
        d.reasonText.clear();
        d.autoSelected = true;
        decisions.append(d);
    }

    return decisions;
}

PhotoRelocationResult relocateBrokenPhotoPaths(const QVector<Student> &students,
                                               const QString &oldPrefix,
                                               const QString &newRoot)
{
    PhotoRelocationResult result;
    const QString cleanNewRoot = QDir::cleanPath(newRoot.trimmed());
    const bool newRootExists = !cleanNewRoot.isEmpty() && QDir(cleanNewRoot).exists();
    QString cleanOldPrefix = QDir::fromNativeSeparators(oldPrefix.trimmed());
    while (cleanOldPrefix.endsWith(QLatin1Char('/')))
        cleanOldPrefix.chop(1);

    // Lazily index images under newRoot for relative-tail / unique-filename fallback.
    bool indexed = false;
    QMap<QString, QStringList> filesByLowerName;
    QMap<QString, QStringList> filesByLowerClassAndName;
    auto ensureIndex = [&]() {
        if (indexed || !newRootExists) return;
        indexed = true;
        QDirIterator it(cleanNewRoot, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo fi(it.next());
            if (!isSupportedImage(fi)) continue;
            const QString cleanPath = QDir::cleanPath(fi.absoluteFilePath());
            const QString lowerName = fi.fileName().toLower();
            filesByLowerName[lowerName].append(cleanPath);
            const QString parentName = fi.dir().dirName().toLower();
            filesByLowerClassAndName[parentName + QLatin1Char('/') + lowerName].append(cleanPath);
        }
    };

    for (const Student &s : students) {
        const QString rawPath = s.photoPath.trimmed();
        if (rawPath.isEmpty()) continue;
        ++result.totalWithPhotos;
        if (QFileInfo::exists(rawPath)) {
            ++result.validCount;
            continue;
        }
        ++result.brokenCount;
        if (!newRootExists) {
            ++result.stillMissingCount;
            continue;
        }

        QString found;
        const QString normOld = QDir::fromNativeSeparators(rawPath);
        // 1) Direct prefix swap
        if (!cleanOldPrefix.isEmpty()
            && normOld.startsWith(cleanOldPrefix + QLatin1Char('/'), Qt::CaseInsensitive)) {
            const QString rel = normOld.mid(cleanOldPrefix.size() + 1);
            const QString candidate = QDir::cleanPath(QDir(cleanNewRoot).filePath(rel));
            if (QFileInfo::exists(candidate)) found = candidate;
        }

        // 2) Relative tail match: <parent>/<file> or <className>/<file>
        if (found.isEmpty()) {
            ensureIndex();
            const QFileInfo oldFi(normOld);
            const QString lowerName = oldFi.fileName().toLower();
            const QString oldParent = oldFi.dir().dirName().toLower();
            const QStringList byParent = filesByLowerClassAndName.value(oldParent + QLatin1Char('/') + lowerName);
            if (byParent.size() == 1) {
                found = byParent.first();
            } else if (!s.className.trimmed().isEmpty()) {
                const QStringList byClass = filesByLowerClassAndName.value(
                    s.className.trimmed().toLower() + QLatin1Char('/') + lowerName);
                if (byClass.size() == 1) found = byClass.first();
            }
            // 3) Unique filename fallback
            if (found.isEmpty()) {
                const QStringList byName = filesByLowerName.value(lowerName);
                if (byName.size() == 1) found = byName.first();
            }
        }

        if (!found.isEmpty())
            result.repairedPaths.insert(s.id, found);
        else
            ++result.stillMissingCount;
    }

    return result;
}
