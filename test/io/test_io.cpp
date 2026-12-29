#include "support.hpp"

#include <csignal>

#include <sys/file.h>
#include <sys/resource.h>
#include <sys/wait.h>

int main()
{
    return run([] {
        Temporary temporary;
        const auto previousRoot = temporary.file("MYHEXEDITOR");
        const auto previousSession = previousRoot + "/session-previous";
        CHECK(::mkdir(previousRoot.c_str(), 0700) == 0);
        CHECK(::mkdir(previousSession.c_str(), 0700) == 0);
        temporary.write("MYHEXEDITOR/session-previous/recovery.bin", {0});
        const int active = ::open((previousSession + "/active.lock").c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
        CHECK(active >= 0 && ::flock(active, LOCK_EX | LOCK_NB) == 0);
        CHECK(recoverySessions().empty());
        CHECK(::close(active) == 0);
        CHECK(recoverySessions() == std::vector<std::string>({previousSession}));
        CHECK(::chmod(previousRoot.c_str(), 0755) == 0);
        CHECK(recoverySessions().empty());
        CHECK(::chmod(previousRoot.c_str(), 0700) == 0);
        removeSession(previousSession);
        CHECK(::rmdir(previousRoot.c_str()) == 0);
        const Bytes initial = {0, 1, 2, 3, 4, 5};
        temporary.write("file.bin", initial);
        {
            Document clean(temporary.file("file.bin"));
            const auto manifest = clean.sessionPath() + "/recovery.bin";
            clean.replace(0, 1, {0xff});
            clean.checkpoint();
            CHECK(::access(manifest.c_str(), F_OK) == 0);
            clean.undo();
            clean.checkpoint();
            CHECK(!clean.dirty() && ::access(manifest.c_str(), F_OK) != 0);
            clean.redo();
            clean.checkpoint();
            CHECK(clean.dirty() && ::access(manifest.c_str(), F_OK) == 0);
            clean.undo();
            const auto tags = clean.sessionPath() + "/annotations.tags";
            exportTags(tags, clean.path(), {{0, 1, "unsaved annotation", "#abcdef"}});
            clean.checkpoint(true);
            clean.checkpoint();
            CHECK(::access(manifest.c_str(), F_OK) == 0);
            CHECK(::unlink(tags.c_str()) == 0);
            clean.checkpoint();
            CHECK(::access(manifest.c_str(), F_OK) != 0);
        }
        Document document(temporary.file("file.bin"));
        document.replace(2, 2, {9, 8, 7});
        document.save(temporary.file("file.bin"));
        CHECK(document.snapshot().read(0, 7) == Bytes({0, 1, 9, 8, 7, 4, 5}));
        CHECK(!document.dirty());
        document.undo();
        CHECK(document.snapshot().read(0, 6) == initial);
        document.redo();
        CHECK(!document.dirty());
        document.replace(0, 1, {11});
        std::atomic<bool> cancelled(true);
        Task task;
        task.cancel = &cancelled;
        expectError([&] { document.save(temporary.file("file.bin"), task); });
        CHECK(Snapshot(std::make_shared<FileSource>(temporary.file("file.bin"))).read(0, 1) == Bytes({0}));
        document.save(temporary.file("file.bin"));
        CHECK(!document.dirty());
        CHECK(::symlink(temporary.file("file.bin").c_str(), temporary.file("link").c_str()) == 0);
        expectError([&] { document.save(temporary.file("link")); });
        CHECK(::link(temporary.file("file.bin").c_str(), temporary.file("hard").c_str()) == 0);
        expectError([&] { document.save(temporary.file("file.bin")); });
        ::unlink(temporary.file("hard").c_str());
        expectError([&] { document.exportRange(temporary.file("file.bin"), 0, 1); });

        temporary.write("outside", {1, 2, 3});
        Document outside(temporary.file("outside"));
        temporary.write("outside", {4, 5});
        expectError([&] { outside.snapshot().read(0, 1); });

        const auto sessionRecord = temporary.file("session-path");
        const auto pid = ::fork();
        CHECK(pid >= 0);
        if( pid == 0 ) {
            try {
                Document crashed(temporary.file("file.bin"));
                crashed.replace(1, 2, {0xff, 0xfe, 0xfd});
                crashed.checkpoint();
                std::ofstream out(sessionRecord);
                out << crashed.sessionPath();
                out.close();
                ::_exit(0);
            } catch( ... ) {
                ::_exit(1);
            }
        }
        int status = 0;
        CHECK(::waitpid(pid, &status, 0) == pid);
        CHECK(status == 0);
        std::ifstream record(sessionRecord);
        std::string session;
        std::getline(record, session);
        auto recovered = Document::recover(session);
        CHECK(recovered->dirty());
        CHECK(recovered->snapshot().read(1, 3) == Bytes({0xff, 0xfe, 0xfd}));
        expectError([&] { Document::recover(session); });
        recovered->save(temporary.file("recovered"));
        CHECK(!recovered->dirty());

        // После Undo до сохранённого состояния авария не должна воскресить отменённую правку.
        const auto undone = ::fork();
        CHECK(undone >= 0);
        if( undone == 0 ) {
            try {
                Document clean(temporary.file("file.bin"));
                clean.replace(0, 1, {0xaa});
                clean.checkpoint();
                clean.undo();
                clean.checkpoint();
                CHECK(!clean.dirty());
                std::ofstream out(sessionRecord);
                out << clean.sessionPath();
                out.close();
                ::_exit(0);
            } catch( ... ) {
                ::_exit(1);
            }
        }
        CHECK(::waitpid(undone, &status, 0) == undone && status == 0);
        record.close();
        record.open(sessionRecord);
        std::getline(record, session);
        CHECK(recoverySessions().empty());
        expectError([&] { Document::recover(session); });
        removeSession(session);

        const auto failed = ::fork();
        CHECK(failed >= 0);
        if( failed == 0 ) {
            std::signal(SIGXFSZ, SIG_IGN);
            const struct rlimit limit
            {
                2, 2
            };
            ::setrlimit(RLIMIT_FSIZE, &limit);
            try {
                atomicExport(Snapshot(std::make_shared<FileSource>(temporary.file("file.bin"))),
                             temporary.file("failed-output"), 0, 7);
            } catch( const std::exception & ) {
                ::_exit(0);
            }
            ::_exit(1);
        }
        CHECK(::waitpid(failed, &status, 0) == failed);
        CHECK(status == 0);
        CHECK(Snapshot(std::make_shared<FileSource>(temporary.file("file.bin"))).read(0, 1) == Bytes({11}));

        // Авария после rename, но до подтверждения Save в GUI: checkpoint уже ссылается на сохранённый исходник.
        const auto saving = ::fork();
        CHECK(saving >= 0);
        if( saving == 0 ) {
            try {
                Document changed(temporary.file("file.bin"));
                changed.replace(0, 1, {0xee});
                const auto prepared = changed.prepareSave(temporary.file("file.bin"));
                std::ofstream out(sessionRecord);
                out << changed.sessionPath();
                out.close();
                prepared.write();
                ::_exit(0);
            } catch( ... ) {
                ::_exit(1);
            }
        }
        CHECK(::waitpid(saving, &status, 0) == saving);
        CHECK(status == 0);
        record.close();
        record.open(sessionRecord);
        std::getline(record, session);
        auto afterSaveCrash = Document::recover(session);
        CHECK(afterSaveCrash->snapshot().read(0, 1) == Bytes({0xee}));
        CHECK(afterSaveCrash->path().empty()); // Изменённый путь требует явного Save As.
        temporary.write("alias", {1, 2, 3});
        const Snapshot alias(std::make_shared<FileSource>(temporary.file("alias")));
        expectError([&] { atomicExport(xorView(alias, {0xff}), temporary.file("alias"), 0, 3); });
    });
}
