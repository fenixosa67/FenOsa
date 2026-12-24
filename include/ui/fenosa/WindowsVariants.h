// FenOsa · GPL-3.0
#pragma once

// Included inside Fenosa after the platform-specific ProgramFamily helpers.
#ifdef Q_OS_WIN
namespace FamilyDiscovery {
    inline bool windowsVersionFolder(const QString &name) {
        // Examples: app-1.0.8, phoenix-2.0.102170, 125.0.6422.141, v3.2-beta.
        static const QRegularExpression pattern(
            R"(^(?:[a-z][a-z0-9._-]*[-_]|v)?\d+(?:\.\d+)+(?:[-+_.][a-z0-9.-]+)?$)", QRegularExpression::CaseInsensitiveOption);
        return pattern.match(name).hasMatch();
    }

    // Only scan siblings within a directory that identifies the product.
    // Two unrelated programs can both have a launcher.exe or Update.exe.
    inline QStringList windowsVariants(const QString &mainPath, const QStringList &observed) {
        const QFileInfo main(mainPath);
        const auto exe = main.fileName();
        const auto product = identity(main.completeBaseName());
        const auto original = main.canonicalPath();
        if (product.size() < 3 || original.isEmpty() || original.startsWith("//") || shared(original) ||
            Configs::ProcessRules::IsSharedHost(exe) || !main.isFile() || main.isSymLink()) return {};
        const auto leaf = QFileInfo(original).fileName();
        const auto base = windowsVersionFolder(leaf) || leaf.compare("Application", Qt::CaseInsensitive) == 0
            ? QFileInfo(original).absolutePath() : original;
        // The regular recursive scan already covers a non-versioned product directory.
        if (base == original || shared(base) || identity(QFileInfo(base).fileName()) != product) return {};

        QStringList result;
        QSet<QString> checked{original.toCaseFolded()};
        const auto consider = [&](const QString &dir) {
            if (result.size() >= 12 || checked.contains(dir.toCaseFolded())) return;
            const QFileInfo folder(dir);
            if (folder.absolutePath().compare(base, Qt::CaseInsensitive) != 0) return;
            checked.insert(dir.toCaseFolded());
            if (!folder.isDir() || folder.isSymLink() || folder.isJunction() || shared(dir)) return;
            const auto root = folder.canonicalFilePath();
            if (root.isEmpty() || root.compare(dir, Qt::CaseInsensitive) != 0) return;
            const QFileInfo binary(root + '/' + exe);
            if (binary.isFile() && !binary.isSymLink() && binary.canonicalPath().compare(root, Qt::CaseInsensitive) == 0)
                result.append(root);
        };

        // Prefer live installations. A product can name a release channel without a version.
        for (const auto &path : observed) {
            const auto local = QDir::fromNativeSeparators(path);
            if (local.startsWith(base + '/', Qt::CaseInsensitive) && QFileInfo(local).fileName().compare(exe, Qt::CaseInsensitive) == 0)
                consider(QFileInfo(local).absolutePath());
        }
        QDirIterator siblings(base, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        int budget = 256;
        while (budget-- > 0 && result.size() < 12 && siblings.hasNext()) {
            const auto folder = siblings.nextFileInfo();
            if (windowsVersionFolder(folder.fileName())) consider(folder.filePath());
        }
        return result;
    }
}
#endif
