#include "filesystem/directory_model.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <limits>
#include <memory_resource>
#include <new>
#include <string>
#include <string_view>
#include <vector>
#include <sys/mman.h>

namespace {
std::atomic<qsizetype> liveGenerations{0}, liveGenerationBytes{0};
}

struct DirectoryModel::Generation {
    struct MappedResource final : std::pmr::memory_resource {
        std::size_t bytes=0;
        void *do_allocate(std::size_t bytes, std::size_t alignment) override {
            const auto page = static_cast<std::size_t>(std::max<long>(1, ::sysconf(_SC_PAGESIZE)));
            bytes = std::max<std::size_t>(bytes, 1);
            if (alignment > page || bytes > std::numeric_limits<std::size_t>::max() - (page - 1)) throw std::bad_alloc();
            const std::size_t mapped = ((bytes + page - 1) / page) * page;
            void *memory = ::mmap(nullptr, mapped, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (memory == MAP_FAILED) throw std::bad_alloc();
            this->bytes += mapped; liveGenerationBytes.fetch_add(static_cast<qsizetype>(mapped),std::memory_order_relaxed);
            return memory;
        }
        void do_deallocate(void *memory, std::size_t bytes, std::size_t) override {
            const auto page = static_cast<std::size_t>(std::max<long>(1, ::sysconf(_SC_PAGESIZE)));
            bytes = std::max<std::size_t>(bytes, 1);
            const std::size_t mapped=((bytes + page - 1) / page) * page;
            this->bytes -= mapped; liveGenerationBytes.fetch_sub(static_cast<qsizetype>(mapped),std::memory_order_relaxed);
            ::munmap(memory, mapped);
        }
        bool do_is_equal(const std::pmr::memory_resource &other) const noexcept override { return this == &other; }
    } upstream;

    struct Entry {
        explicit Entry(std::pmr::memory_resource *resource) : nativeName(resource), name(resource) {}
        std::pmr::string nativeName;
        std::pmr::u16string name;
        bool directory=false, file=false, symlink=false, broken=false;
        bool readable=false, writable=false, executable=false, hidden=false, special=false;
        qint64 size=0;
        QDateTime modified;
        QString icon;
    };

    std::pmr::monotonic_buffer_resource arena{&upstream};
    std::pmr::vector<Entry> entries{&arena};
    Generation(){liveGenerations.fetch_add(1,std::memory_order_relaxed);}
    ~Generation(){liveGenerations.fetch_sub(1,std::memory_order_relaxed);}
};

namespace {
QString entryName(const auto &entry) {
    return QString::fromUtf16(entry.name.data(), static_cast<qsizetype>(entry.name.size()));
}
QStringView entryView(const auto &entry) { return {entry.name.data(), static_cast<qsizetype>(entry.name.size())}; }

void traceNavigation(const char *stage, quint64 generation, const QByteArray &path, bool cancelled) {
    if (!qEnvironmentVariableIsSet("ORBIT_VALIDATION_TRACE")) return;
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    std::fprintf(stderr, "ORBIT_TRACE stage=%s generation=%llu cancelled=%d monotonic_us=%lld native_path_hex=%s\n",
                 stage, static_cast<unsigned long long>(generation), cancelled ? 1 : 0,
                 static_cast<long long>(us), path.toHex().constData());
    std::fflush(stderr);
}

QString displayName(const QByteArray &bytes) {
    const QString decoded = QString::fromUtf8(bytes.constData(), bytes.size());
    if (!decoded.contains(QChar::ReplacementCharacter)) return decoded;
    QString result;
    for (char raw : bytes) {
        const auto c=static_cast<unsigned char>(raw);
        if (c >= 0x20 && c < 0x7f && c != '\\') result += QChar(c);
        else result += QStringLiteral("\\x%1").arg(c, 2, 16, QLatin1Char('0'));
    }
    return result;
}
QByteArray nativeChildPath(const QByteArray &parent, const QByteArray &name) {
    return parent + (parent.endsWith('/') ? QByteArray() : QByteArray("/")) + name;
}
QString iconFor(const QString &name, bool dir, bool symlink, bool broken, bool home) {
    if (broken) return QStringLiteral("symlink-broken");
    if (home) return QStringLiteral("location-home");
    static const QHash<QString,QString> folderIcons{{"downloads","folder-downloads"},{"documents","folder-documents"},
        {"pictures","folder-pictures"},{"photos","folder-pictures"},{"music","folder-music"},{"videos","folder-videos"}};
    static const QHash<QString,QString> exactIcons{{"readme","file-readme"},{"license","file-license"},{"makefile","file-code"}};
    static const QHash<QString,QString> extensionIcons{{"png","file-image"},{"jpg","file-image"},{"jpeg","file-image"},{"svg","file-image"},
        {"txt","file-text"},{"md","file-text"},{"pdf","file-pdf"},{"mp3","file-audio"},{"flac","file-audio"},
        {"mp4","file-video"},{"mkv","file-video"},{"zip","file-archive"},{"gz","file-archive"},{"tar","file-archive"}};
    if (dir) {
        const QString base = name.toLower();
        if (folderIcons.contains(base)) return folderIcons.value(base);
        return symlink ? QStringLiteral("folder-symlink") : QStringLiteral("folder");
    }
    const QString lower=name.toLower();
    if (exactIcons.contains(lower)) return exactIcons.value(lower);
    const QString ext=QFileInfo(name).suffix().toLower();
    if (extensionIcons.contains(ext)) return extensionIcons.value(ext);
    return symlink ? QStringLiteral("file-symlink") : QStringLiteral("file");
}
}

DirectoryModel::DirectoryModel(QObject *parent) : QAbstractListModel(parent), m_watchTimer(new QTimer(this)) {
    m_pool.setMaxThreadCount(2); m_pool.setExpiryTimeout(1000); m_watchTimer->setSingleShot(true);
    connect(m_watchTimer, &QTimer::timeout, this, &DirectoryModel::refresh);
    m_inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (m_inotify >= 0) {
        auto *notifier = new QSocketNotifier(m_inotify, QSocketNotifier::Read, this);
        connect(notifier, &QSocketNotifier::activated, this, [this] {
            char buffer[8192]; bool reconcile=false;
            ssize_t bytesRead=0;
            while ((bytesRead=read(m_inotify, buffer, sizeof(buffer))) > 0) {
                for (char *p=buffer; p < buffer + bytesRead;) {
                    auto *ev=reinterpret_cast<inotify_event *>(p);
                    if (ev->mask & IN_Q_OVERFLOW) reconcile=true;
                    else if (ev->wd==m_watch) {
                        reconcile=true;
                        if (ev->mask & (IN_IGNORED | IN_DELETE_SELF | IN_MOVE_SELF)) {m_watch=-1;m_watchPath.clear();}
                    }
                    p += sizeof(inotify_event) + ev->len;
                }
            }
            if(reconcile)m_watchTimer->start(80);
        });
    }
    request(QDir::homePath(), 0);
}
DirectoryModel::~DirectoryModel() {
    if (m_cancel) m_cancel->store(true);
    if (m_viewCancel) m_viewCancel->store(true);
    m_pool.waitForDone();
    if (m_watch >= 0 && m_inotify >= 0) inotify_rm_watch(m_inotify,m_watch);
    if (m_inotify >= 0) close(m_inotify);
}
QString DirectoryModel::path() const{return m_path;} QString DirectoryModel::requestedPath() const{return m_requestedPath;}
QString DirectoryModel::errorString() const{return m_error;} QString DirectoryModel::state() const{return m_state;}
int DirectoryModel::historySize() const{return static_cast<int>(m_history.size());} int DirectoryModel::historyIndex() const{return m_historyIndex;}
qsizetype DirectoryModel::liveGenerationCount(){return liveGenerations.load(std::memory_order_relaxed);}
qsizetype DirectoryModel::liveGenerationMappedBytes(){return liveGenerationBytes.load(std::memory_order_relaxed);}
bool DirectoryModel::showHidden()const{return m_showHidden;} bool DirectoryModel::directoriesFirst()const{return m_directoriesFirst;}
QString DirectoryModel::sortField()const{return m_sortField;} bool DirectoryModel::ascending()const{return m_ascending;} QString DirectoryModel::filter()const{return m_filter;}
void DirectoryModel::setPath(const QString &p){request(p,0);} void DirectoryModel::enter(int row){if(m_entries&&row>=0&&row<m_visible.size()){const auto &e=m_entries->entries.at(static_cast<std::size_t>(m_visible.at(row)));if(e.directory)request(QDir(m_path).absoluteFilePath(entryName(e)),0,nativeChildPath(m_nativePath,QByteArray(e.nativeName.data(),static_cast<qsizetype>(e.nativeName.size()))));}} void DirectoryModel::back(){if(m_historyIndex>0)request(QFile::decodeName(m_nativeHistory.at(m_historyIndex-1)),-1,m_nativeHistory.at(m_historyIndex-1));}
void DirectoryModel::forward(){if(m_historyIndex+1<m_history.size())request(QFile::decodeName(m_nativeHistory.at(m_historyIndex+1)),1,m_nativeHistory.at(m_historyIndex+1));}
void DirectoryModel::parentDirectory(){if(m_nativePath.isEmpty())return;QByteArray p=m_nativePath;while(p.size()>1&&p.endsWith('/'))p.chop(1);const qsizetype slash=p.lastIndexOf('/');if(slash<0)return;p=slash==0?QByteArray("/"):p.left(slash);if(p!=m_nativePath)request(QFile::decodeName(p),0,p);}
void DirectoryModel::home(){request(QDir::homePath(),0);} void DirectoryModel::refresh(){if(m_state==QLatin1String("loading")){m_refreshPending=true;return;}if(!m_watchPath.isEmpty())request(QFile::decodeName(m_watchPath),2,m_watchPath);else if(!m_nativePath.isEmpty())request(m_path,2,m_nativePath);}
QStringList DirectoryModel::breadcrumbs()const{QStringList parts;const QString clean=QDir::cleanPath(m_path);if(clean.startsWith('/'))parts<<QStringLiteral("/");for(const auto &part:clean.split('/',Qt::SkipEmptyParts))parts<<part;return parts;}
void DirectoryModel::setShowHidden(bool v){if(m_showHidden==v)return;m_showHidden=v;emit showHiddenChanged();rebuildVisible();}
void DirectoryModel::setDirectoriesFirst(bool v){if(m_directoriesFirst==v)return;m_directoriesFirst=v;emit sortChanged();rebuildVisible();}
void DirectoryModel::setSortField(const QString &v){if(v!=QLatin1String("name")&&v!=QLatin1String("size")&&v!=QLatin1String("modified")&&v!=QLatin1String("type"))return;if(m_sortField==v)return;m_sortField=v;emit sortChanged();rebuildVisible();}
void DirectoryModel::setAscending(bool v){if(m_ascending==v)return;m_ascending=v;emit sortChanged();rebuildVisible();}
void DirectoryModel::setFilter(const QString &v){if(m_filter==v)return;m_filter=v;emit filterChanged();rebuildVisible();}
void DirectoryModel::request(const QString &input,int action,const QByteArray &native){
    const QString base=m_path.isEmpty()?QDir::currentPath():m_path;
    const QString candidate=native.isEmpty()?QDir::cleanPath(QDir(base).absoluteFilePath(input)):QDir::cleanPath(displayName(native));
    if(m_cancel)m_cancel->store(true);
    if(m_viewCancel)m_viewCancel->store(true);
    ++m_viewGeneration;
    m_cancel=std::make_shared<std::atomic_bool>(false); const auto cancel=m_cancel; const quint64 generation=++m_generation;
    const bool requestChanged=m_requestedPath!=candidate;m_requestedPath=candidate;if(requestChanged)emit requestedPathChanged();
    if(m_state!=QLatin1String("loading")){m_state=QStringLiteral("loading");emit stateChanged();}
    m_error.clear();emit errorStringChanged();
    const QByteArray targetNative=native.isEmpty()?QFile::encodeName(candidate):native;
    traceNavigation("request", generation, targetNative, false);
    installWatch(targetNative);
    auto *self=this;
    traceNavigation("worker-scheduled", generation, targetNative, false);
    m_pool.start(QRunnable::create([self,cancel,candidate,generation,action,targetNative]{
        traceNavigation("worker-started", generation, targetNative, cancel->load());
        const QByteArray homePath=QFile::encodeName(QDir::homePath());
        const qsizetype homeSlash=homePath.lastIndexOf('/');
        const QByteArray homeParent=homeSlash==0?QByteArray("/"):homePath.left(homeSlash);
        const QByteArray homeName=homePath.mid(homeSlash+1);
        auto result=std::make_shared<Generation>(); QString error;
        DIR *dir=opendir(targetNative.constData());
        if(!dir) error=QString::fromLocal8Bit(strerror(errno));
        else {
            errno=0;
            while(!cancel->load()) {
                dirent *item=readdir(dir); if(!item)break;
                const QByteArray name(item->d_name); if(name=="."||name=="..")continue;
                struct stat ls{}; const int dfd=dirfd(dir); if(fstatat(dfd,name.constData(),&ls,AT_SYMLINK_NOFOLLOW)!=0)continue;
                struct stat st=ls; const bool link=S_ISLNK(ls.st_mode); bool broken=false;
                if(link&&fstatat(dfd,name.constData(),&st,0)!=0){broken=true;st=ls;}
                Generation::Entry e(&result->arena); e.nativeName.assign(name.constData(),static_cast<std::size_t>(name.size()));
                const QString decoded=displayName(name);e.name.reserve(static_cast<std::size_t>(decoded.size()));
                for(qsizetype i=0;i<decoded.size();++i)e.name.push_back(static_cast<char16_t>(decoded.at(i).unicode()));
                e.symlink=link;e.broken=broken;e.directory=S_ISDIR(st.st_mode);e.file=S_ISREG(st.st_mode);e.special=!e.directory&&!e.file&&!link;
                e.readable=(st.st_mode&S_IRUSR)||(st.st_mode&S_IRGRP)||(st.st_mode&S_IROTH);e.writable=(st.st_mode&S_IWUSR)||(st.st_mode&S_IWGRP)||(st.st_mode&S_IWOTH);e.executable=(st.st_mode&S_IXUSR)||(st.st_mode&S_IXGRP)||(st.st_mode&S_IXOTH);
                e.hidden=name.startsWith('.');e.size=static_cast<qint64>(st.st_size);e.modified=QDateTime::fromSecsSinceEpoch(st.st_mtime);
                e.icon=iconFor(decoded,e.directory,link,broken,targetNative==homeParent&&name==homeName);result->entries.push_back(std::move(e)); errno=0;
            }
            if(errno && error.isEmpty())error=QString::fromLocal8Bit(strerror(errno));
            closedir(dir);
        }
        traceNavigation("enumeration-complete", generation, targetNative, cancel->load());
        if(cancel->load()) { traceNavigation("worker-cancelled", generation, targetNative, true); return; }
        if(error.isEmpty())for(qsizetype start=0;start<static_cast<qsizetype>(result->entries.size());start+=256){
            const qsizetype end=std::min(start+256,static_cast<qsizetype>(result->entries.size()));
            const bool first=start==0;
            QMetaObject::invokeMethod(self,[self,cancel,candidate,generation,action,targetNative,result,start,end,first]()mutable{
                if(!cancel->load()&&self->m_generation==generation)self->appendBatch(result,start,end,candidate,targetNative,action,first);
            },Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(self,[self,cancel,candidate,generation,action,targetNative,result,empty=result->entries.empty(),error=std::move(error)]()mutable{
            if(cancel->load()||self->m_generation!=generation)return;
            if(!error.isEmpty()) {self->m_refreshPending=false;self->installWatch(self->m_nativePath);self->m_error=error;self->m_state=QStringLiteral("error");emit self->errorStringChanged();emit self->stateChanged();if(self->m_requestedPath!=self->m_path){self->m_requestedPath=self->m_path;emit self->requestedPathChanged();}return;}
            if(empty){if(self->m_viewCancel)self->m_viewCancel->store(true);++self->m_viewGeneration;self->commitPath(candidate,targetNative,action);self->beginResetModel();self->m_entries.reset();self->m_entryCount=0;QList<qsizetype>().swap(self->m_visible);self->endResetModel();}
            self->m_error.clear();emit self->errorStringChanged();self->rebuildVisible();self->installWatch(targetNative);
        },Qt::QueuedConnection);
    }));
}
void DirectoryModel::commitPath(const QString &candidate,const QByteArray &native,int action){
    const bool changed=m_path!=candidate;m_path=candidate;m_nativePath=native;if(changed)emit pathChanged();
    if(action==0){if(m_historyIndex<0||m_nativeHistory.value(m_historyIndex)!=native){m_history=m_history.mid(0,m_historyIndex+1);m_nativeHistory=m_nativeHistory.mid(0,m_historyIndex+1);m_history.append(candidate);m_nativeHistory.append(native);if(m_history.size()>256){m_history.removeFirst();m_nativeHistory.removeFirst();}m_historyIndex=static_cast<int>(m_history.size()-1);}}
    else if(action==-1)--m_historyIndex;else if(action==1)++m_historyIndex;
}
void DirectoryModel::appendBatch(std::shared_ptr<const Generation> entries,qsizetype start,qsizetype end,const QString &candidate,const QByteArray &native,int action,bool first){
    if(first)traceNavigation("first-batch-inserted", m_generation, native, false);
    if(first){if(m_viewCancel)m_viewCancel->store(true);++m_viewGeneration;commitPath(candidate,native,action);beginResetModel();m_entries=entries;m_entryCount=0;QList<qsizetype>().swap(m_visible);endResetModel();}
    int visibleCount=0;for(qsizetype i=start;i<end;++i){const auto &e=entries->entries.at(static_cast<std::size_t>(i));if((m_showHidden||!e.hidden)&&(m_filter.isEmpty()||entryView(e).contains(m_filter,Qt::CaseInsensitive)))++visibleCount;}
    const int firstRow=static_cast<int>(m_visible.size());if(visibleCount)beginInsertRows({},firstRow,firstRow+visibleCount-1);
    for(qsizetype i=start;i<end;++i){const auto &e=entries->entries.at(static_cast<std::size_t>(i));if((m_showHidden||!e.hidden)&&(m_filter.isEmpty()||entryView(e).contains(m_filter,Qt::CaseInsensitive)))m_visible.append(i);}
    m_entryCount=end;
    if(visibleCount)endInsertRows();
}
void DirectoryModel::installWatch(const QByteArray &path){if(m_inotify<0||(m_watchPath==path&&m_watch>=0))return;const int watch=inotify_add_watch(m_inotify,path.constData(),IN_CREATE|IN_DELETE|IN_MOVED_FROM|IN_MOVED_TO|IN_ATTRIB|IN_CLOSE_WRITE|IN_DELETE_SELF|IN_MOVE_SELF|IN_ONLYDIR);if(watch<0)return;if(watch==m_watch){m_watchPath=path;return;}if(m_watch>=0)inotify_rm_watch(m_inotify,m_watch);m_watch=watch;m_watchPath=path;}
void DirectoryModel::rebuildVisible(){
    if(m_viewCancel)m_viewCancel->store(true);
    m_viewCancel=std::make_shared<std::atomic_bool>(false);const auto cancel=m_viewCancel;const quint64 generation=++m_viewGeneration;
    const auto entries=m_entries;const qsizetype entryCount=m_entryCount;const bool hidden=m_showHidden,dirsFirst=m_directoriesFirst,ascending=m_ascending;const QString filter=m_filter,field=m_sortField;const bool finishLoading=m_state==QLatin1String("loading");auto *self=this;
    m_pool.start(QRunnable::create([self,cancel,generation,entries,entryCount,hidden,dirsFirst,ascending,filter,field,finishLoading]{
        QList<qsizetype> items;if(entries){items.reserve(entryCount);for(qsizetype i=0;i<entryCount;++i){if(cancel->load())return;const auto &e=entries->entries.at(static_cast<std::size_t>(i));if((hidden||!e.hidden)&&(filter.isEmpty()||entryView(e).contains(filter,Qt::CaseInsensitive)))items.append(i);}}
        std::sort(items.begin(),items.end(),[&](qsizetype ai,qsizetype bi){const auto &a=entries->entries.at(static_cast<std::size_t>(ai));const auto &b=entries->entries.at(static_cast<std::size_t>(bi));if(dirsFirst&&a.directory!=b.directory)return a.directory;
            int cmp=0;if(field==QLatin1String("size"))cmp=a.size<b.size?-1:a.size>b.size?1:0;else if(field==QLatin1String("modified"))cmp=a.modified<b.modified?-1:a.modified>b.modified?1:0;else if(field==QLatin1String("type")){const auto suffix=[](QStringView value){const qsizetype dot=value.lastIndexOf(u'.');return dot<0?QStringView{}:value.sliced(dot+1);};cmp=suffix(entryView(a)).compare(suffix(entryView(b)),Qt::CaseInsensitive);}else cmp=entryView(a).compare(entryView(b),Qt::CaseInsensitive);
            if(cmp==0)cmp=std::string_view(a.nativeName.data(),a.nativeName.size()).compare(std::string_view(b.nativeName.data(),b.nativeName.size()));
            return ascending?cmp<0:cmp>0;});
        if(cancel->load())return;
        QMetaObject::invokeMethod(self,[self,cancel,generation,items=std::move(items),finishLoading]()mutable{if(cancel->load()||self->m_viewGeneration!=generation)return;
            self->beginResetModel();self->m_visible=std::move(items);self->endResetModel();if(finishLoading&&self->m_state==QLatin1String("loading")){traceNavigation("model-ready", generation, self->m_nativePath, false);self->m_state=QStringLiteral("ready");emit self->stateChanged();if(self->m_refreshPending){self->m_refreshPending=false;self->refresh();}}},Qt::QueuedConnection);
    }));
}
int DirectoryModel::rowCount(const QModelIndex &p)const{return p.isValid()?0:static_cast<int>(m_visible.size());}
QVariant DirectoryModel::data(const QModelIndex&i,int role)const{if(!m_entries||!i.isValid()||i.row()<0||i.row()>=m_visible.size())return{};const auto &e=m_entries->entries.at(static_cast<std::size_t>(m_visible.at(i.row())));switch(role){case NameRole:return entryName(e);case PathRole:return QDir(m_path).absoluteFilePath(entryName(e));case NativeNameRole:return QByteArray(e.nativeName.data(),static_cast<qsizetype>(e.nativeName.size()));case NativePathRole:return nativeChildPath(m_nativePath,QByteArray(e.nativeName.data(),static_cast<qsizetype>(e.nativeName.size())));case IsDirectoryRole:return e.directory;case IsFileRole:return e.file;case IsSymlinkRole:return e.symlink;case IsBrokenSymlinkRole:return e.broken;case IsReadableRole:return e.readable;case IsWritableRole:return e.writable;case IsExecutableRole:return e.executable;case SizeRole:return e.size;case ModifiedRole:return e.modified;case IsHiddenRole:return e.hidden;case IsSpecialRole:return e.special;case IconKeyRole:return e.icon;default:return{};}}
QHash<int,QByteArray> DirectoryModel::roleNames()const{return{{NameRole,"name"},{PathRole,"path"},{NativeNameRole,"nativeName"},{NativePathRole,"nativePath"},{IsDirectoryRole,"isDirectory"},{IsFileRole,"isFile"},{IsSymlinkRole,"isSymlink"},{IsBrokenSymlinkRole,"isBrokenSymlink"},{IsReadableRole,"isReadable"},{IsWritableRole,"isWritable"},{IsExecutableRole,"isExecutable"},{SizeRole,"size"},{ModifiedRole,"modified"},{IsHiddenRole,"isHidden"},{IsSpecialRole,"isSpecial"},{IconKeyRole,"iconKey"}};}
