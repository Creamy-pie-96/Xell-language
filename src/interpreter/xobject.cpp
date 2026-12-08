#include "xobject.hpp"
#include "../module/xmodule.hpp"
#include "../lib/errors/error.hpp"
#include "../builtins/builtin_registry.hpp"
#include "../xobject/gc.hpp"
#include <sstream>
#include <cmath>
#include <cstring>
#include <cassert>
#include <iostream>
#include <atomic>

namespace xell
{

    // ========================================================================
    // Global allocation counter (debug / test only)
    // ========================================================================

    static std::atomic<int64_t> g_liveAllocs{0};

    int64_t XObject::liveAllocations() { return g_liveAllocs.load(std::memory_order_relaxed); }
    void XObject::resetAllocationCounter() { g_liveAllocs.store(0, std::memory_order_relaxed); }

    void XObject::notifyGCFreed(size_t count)
    {
        g_liveAllocs.fetch_sub(static_cast<int64_t>(count), std::memory_order_relaxed);
    }

    // ========================================================================
    // xtype_name — human-readable type tag
    // ========================================================================

    const char *xtype_name(XType t)
    {
        switch (t)
        {
        case XType::NONE:
            return "none";
        case XType::INT:
            return "int";
        case XType::FLOAT:
            return "float";
        case XType::COMPLEX:
            return "complex";
        case XType::BOOL:
            return "bool";
        case XType::STRING:
            return "string";
        case XType::LIST:
            return "list";
        case XType::TUPLE:
            return "tuple";
        case XType::SET:
            return "set";
        case XType::FROZEN_SET:
            return "frozen_set";
        case XType::MAP:
            return "map";
        case XType::FUNCTION:
            return "function";
        case XType::ENUM:
            return "enum";
        case XType::BYTES:
            return "bytes";
        case XType::GENERATOR:
            return "generator";
        case XType::STRUCT_DEF:
            return "struct_def";
        case XType::INSTANCE:
            return "instance";
        case XType::MODULE:
            return "module";
        case XType::NATIVE_FN:
            return "native_fn";
        }
        return "unknown";
    }

    // ========================================================================
    // XSet methods
    // ========================================================================

    void XSet::add(const XObject &elem) { table.set(elem, true); }
    bool XSet::remove(const XObject &elem) { return table.remove(elem); }
    bool XSet::has(const XObject &elem) const { return table.has(elem); }
    size_t XSet::size() const { return table.size(); }
    bool XSet::empty() const { return table.empty(); }
    void XSet::clear() { table.clear(); }
    std::vector<XObject> XSet::elements() const { return table.keys(); }

    // ========================================================================
    // XMap methods
    // ========================================================================

    void XMap::set(const XObject &key, XObject value) { table.set(key, std::move(value)); }
    XObject *XMap::get(const XObject &key) { return table.get(key); }
    const XObject *XMap::get(const XObject &key) const { return table.get(key); }
    bool XMap::has(const XObject &key) const { return table.has(key); }
    bool XMap::remove(const XObject &key) { return table.remove(key); }

    // String key convenience
    void XMap::set(const std::string &key, XObject value)
    {
        XObject k = XObject::makeString(key);
        table.set(k, std::move(value));
    }
    XObject *XMap::get(const std::string &key)
    {
        XObject k = XObject::makeString(key);
        return table.get(k);
    }
    const XObject *XMap::get(const std::string &key) const
    {
        XObject k = XObject::makeString(key);
        return table.get(k);
    }
    bool XMap::has(const std::string &key) const
    {
        XObject k = XObject::makeString(key);
        return table.has(k);
    }

    size_t XMap::size() const { return table.size(); }
    bool XMap::empty() const { return table.empty(); }
    void XMap::clear() { table.clear(); }

    // ========================================================================
    // Payload allocation helpers (raw new/delete, tracked)
    // ========================================================================

    static XData *allocData(XType type, void *payload)
    {
        g_liveAllocs.fetch_add(1, std::memory_order_relaxed);
        XData *data = new XData(type, payload);
        if (isGCContainerType(static_cast<uint8_t>(type)))
            GCHeap::instance().track(data);
        return data;
    }

    // GeneratorState destructor — defined here because XObject is now complete
    GeneratorState::~GeneratorState()
    {
        cancelled = true;
        if (worker.joinable())
        {
            if (worker.get_id() != std::this_thread::get_id())
            {
                // If generator is abandoned, we need to let it finish
                {
                    std::lock_guard<std::mutex> lk(mtx);
                    phase = DONE; // signal generator to exit
                }
                cv.notify_all();
                worker.join();
            }
            else
            {
                worker.detach();
            }
        }
        delete yieldedValue;
    }

    bool GeneratorState::advance(std::vector<std::string> &out, XObject &outVal, bool streamOut)
    {
        std::lock_guard<std::mutex> callLk(callMtx);
        std::unique_lock<std::mutex> lk(mtx);

        auto flushOutput = [&]()
        {
            for (auto &line : pendingOutput)
            {
                if (streamOut)
                    std::cout << line << "\n" << std::flush;
                out.push_back(std::move(line));
            }
            pendingOutput.clear();
        };

        if (phase == DONE)
        {
            flushOutput();
            if (error)
                std::rethrow_exception(error);
            outVal = XObject::makeNone();
            return true;
        }

        started = true;
        phase = RUNNING;
        lk.unlock();
        cv.notify_all();
        lk.lock();

        cv.wait(lk, [this]
                { return phase == YIELDED || phase == DONE; });

        flushOutput();

        if (phase == YIELDED && yieldedValue)
        {
            outVal = yieldedValue->clone();
            return false;
        }

        if (error)
            std::rethrow_exception(error);
        outVal = XObject::makeNone();
        return true;
    }

    void XObject::freePayload(XType type, void *payload)
    {
        if (!payload)
            return;

        switch (type)
        {
        case XType::NONE:
            break; // no payload
        case XType::INT:
            delete static_cast<int64_t *>(payload);
            break;
        case XType::FLOAT:
            delete static_cast<double *>(payload);
            break;
        case XType::COMPLEX:
            delete static_cast<XComplex *>(payload);
            break;
        case XType::BOOL:
            delete static_cast<bool *>(payload);
            break;
        case XType::STRING:
            delete static_cast<std::string *>(payload);
            break;
        case XType::LIST:
            delete static_cast<XList *>(payload);
            break;
        case XType::TUPLE:
            delete static_cast<XTuple *>(payload);
            break;
        case XType::SET:
            delete static_cast<XSet *>(payload);
            break;
        case XType::FROZEN_SET:
            delete static_cast<XSet *>(payload);
            break;
        case XType::MAP:
            delete static_cast<XMap *>(payload);
            break;
        case XType::FUNCTION:
            delete static_cast<XFunction *>(payload);
            break;
        case XType::ENUM:
            delete static_cast<XEnum *>(payload);
            break;
        case XType::BYTES:
            delete static_cast<XBytes *>(payload);
            break;
        case XType::GENERATOR:
            delete static_cast<XGenerator *>(payload);
            break;
        case XType::STRUCT_DEF:
            delete static_cast<std::shared_ptr<XStructDef> *>(payload);
            break;
        case XType::INSTANCE:
            delete static_cast<XInstance *>(payload);
            break;
        case XType::MODULE:
            delete static_cast<std::shared_ptr<XModule> *>(payload);
            break;
        case XType::NATIVE_FN:
            delete static_cast<XNativeFunction *>(payload);
            break;
        }
    }

    // ========================================================================
    // Factory methods
    // ========================================================================

    XObject XObject::makeNone()
    {
        return XObject(allocData(XType::NONE, nullptr));
    }

    XObject XObject::makeInt(int64_t value)
    {
        int64_t *p = new int64_t(value);
        return XObject(allocData(XType::INT, p));
    }

    XObject XObject::makeFloat(double value)
    {
        double *p = new double(value);
        return XObject(allocData(XType::FLOAT, p));
    }

    XObject XObject::makeNumber(double value)
    {
        // Backward compat: creates FLOAT
        double *p = new double(value);
        return XObject(allocData(XType::FLOAT, p));
    }

    XObject XObject::makeComplex(double real, double imag)
    {
        XComplex *p = new XComplex(real, imag);
        return XObject(allocData(XType::COMPLEX, p));
    }

    XObject XObject::makeComplex(const XComplex &c)
    {
        XComplex *p = new XComplex(c);
        return XObject(allocData(XType::COMPLEX, p));
    }

    XObject XObject::makeBool(bool value)
    {
        bool *p = new bool(value);
        return XObject(allocData(XType::BOOL, p));
    }

    XObject XObject::makeString(const std::string &value)
    {
        std::string *p = new std::string(value);
        return XObject(allocData(XType::STRING, p));
    }

    XObject XObject::makeString(std::string &&value)
    {
        std::string *p = new std::string(std::move(value));
        return XObject(allocData(XType::STRING, p));
    }

    XObject XObject::makeList()
    {
        XList *p = new XList();
        return XObject(allocData(XType::LIST, p));
    }

    XObject XObject::makeList(XList &&elements)
    {
        XList *p = new XList(std::move(elements));
        return XObject(allocData(XType::LIST, p));
    }

    XObject XObject::makeTuple(XTuple &&elements)
    {
        XTuple *p = new XTuple(std::move(elements));
        return XObject(allocData(XType::TUPLE, p));
    }

    XObject XObject::makeSet()
    {
        XSet *p = new XSet();
        return XObject(allocData(XType::SET, p));
    }

    XObject XObject::makeSet(XSet &&set)
    {
        XSet *p = new XSet(std::move(set));
        return XObject(allocData(XType::SET, p));
    }

    XObject XObject::makeFrozenSet()
    {
        XSet *p = new XSet();
        return XObject(allocData(XType::FROZEN_SET, p));
    }

    XObject XObject::makeFrozenSet(XSet &&set)
    {
        XSet *p = new XSet(std::move(set));
        return XObject(allocData(XType::FROZEN_SET, p));
    }

    XObject XObject::makeMap()
    {
        XMap *p = new XMap();
        return XObject(allocData(XType::MAP, p));
    }

    XObject XObject::makeMap(XMap &&map)
    {
        XMap *p = new XMap(std::move(map));
        return XObject(allocData(XType::MAP, p));
    }

    XObject XObject::makeFunction(const std::string &name,
                                  const std::vector<std::string> &params,
                                  const std::vector<std::unique_ptr<Stmt>> *body,
                                  std::shared_ptr<Environment> closureEnv)
    {
        XFunction *p = new XFunction(name, params, body, std::move(closureEnv));
        return XObject(allocData(XType::FUNCTION, p));
    }

    XObject XObject::makeEnum(XEnum &&enumDef)
    {
        XEnum *p = new XEnum(std::move(enumDef));
        return XObject(allocData(XType::ENUM, p));
    }

    XObject XObject::makeBytes(XBytes &&bytes)
    {
        XBytes *p = new XBytes(std::move(bytes));
        return XObject(allocData(XType::BYTES, p));
    }

    XObject XObject::makeBytes(const std::string &data)
    {
        XBytes *p = new XBytes(data);
        return XObject(allocData(XType::BYTES, p));
    }

    XObject XObject::makeBytes(std::vector<uint8_t> &&data)
    {
        XBytes *p = new XBytes(std::move(data));
        return XObject(allocData(XType::BYTES, p));
    }

    XObject XObject::makeGenerator(XGenerator &&gen)
    {
        XGenerator *p = new XGenerator(std::move(gen));
        return XObject(allocData(XType::GENERATOR, p));
    }

    XObject XObject::makeStructDef(std::shared_ptr<XStructDef> def)
    {
        auto *p = new std::shared_ptr<XStructDef>(std::move(def));
        return XObject(allocData(XType::STRUCT_DEF, p));
    }

    XObject XObject::makeInstance(XInstance &&inst)
    {
        auto *p = new XInstance(std::move(inst));
        return XObject(allocData(XType::INSTANCE, p));
    }

    XObject XObject::makeModule(std::shared_ptr<XModule> mod)
    {
        auto *p = new std::shared_ptr<XModule>(std::move(mod));
        return XObject(allocData(XType::MODULE, p));
    }
    XObject XObject::makeNativeFunction(const std::string &name, BuiltinFn fn) {
    auto *p = new XNativeFunction{name, std::move(fn)};
    return XObject(allocData(XType::NATIVE_FN, p));
}
    // ========================================================================
    // Default constructor → none
    // ========================================================================

    XObject::XObject()
        : data_(allocData(XType::NONE, nullptr)) {}

    // ========================================================================
    // Private: construct from raw XData
    // ========================================================================

    XObject::XObject(XData *data)
        : data_(data) {}

    // ========================================================================
    // Ref counting
    // ========================================================================

    void XObject::retain()
    {
        if (data_)
            data_->refCount.fetch_add(1, std::memory_order_relaxed);
    }

    void XObject::release()
    {
        if (!data_)
            return;

        // If this object is being freed by the cycle collector,
        // just null our handle and return — the GC owns the deallocation.
        if (data_->gc_collecting)
        {
            data_ = nullptr;
            return;
        }

        if (data_->refCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
        {
            // Old value was 1 → now 0, we own the last reference
            if (data_->gc_tracked)
                GCHeap::instance().untrack(data_);
            freePayload(data_->type, data_->payload);
            delete data_;
            g_liveAllocs.fetch_sub(1, std::memory_order_relaxed);
        }
        data_ = nullptr;
    }

    // ========================================================================
    // Big Five
    // ========================================================================

    XObject::~XObject()
    {
        release();
    }

    XObject::XObject(const XObject &other)
        : data_(other.data_)
    {
        retain();
    }

    XObject &XObject::operator=(const XObject &other)
    {
        if (this != &other)
        {
            release();
            data_ = other.data_;
            retain();
        }
        return *this;
    }

    XObject::XObject(XObject &&other) noexcept
        : data_(other.data_)
    {
        other.data_ = nullptr;
    }

    XObject &XObject::operator=(XObject &&other) noexcept
    {
        if (this != &other)
        {
            release();
            data_ = other.data_;
            other.data_ = nullptr;
        }
        return *this;
    }

    // ========================================================================
    // Type queries
    // ========================================================================

    XType XObject::type() const { return data_ ? data_->type : XType::NONE; }
    bool XObject::isNone() const { return type() == XType::NONE; }
    bool XObject::isInt() const { return type() == XType::INT; }
    bool XObject::isFloat() const { return type() == XType::FLOAT; }
    bool XObject::isComplex() const { return type() == XType::COMPLEX; }
    bool XObject::isNumber() const { return type() == XType::INT || type() == XType::FLOAT; }
    bool XObject::isNumeric() const { return type() == XType::INT || type() == XType::FLOAT || type() == XType::COMPLEX; }
    bool XObject::isBool() const { return type() == XType::BOOL; }
    bool XObject::isString() const { return type() == XType::STRING; }
    bool XObject::isList() const { return type() == XType::LIST; }
    bool XObject::isTuple() const { return type() == XType::TUPLE; }
    bool XObject::isSet() const { return type() == XType::SET; }
    bool XObject::isFrozenSet() const { return type() == XType::FROZEN_SET; }
    bool XObject::isMap() const { return type() == XType::MAP; }
    bool XObject::isFunction() const { return type() == XType::FUNCTION; }
    bool XObject::isEnum() const { return type() == XType::ENUM; }
    bool XObject::isBytes() const { return type() == XType::BYTES; }
    bool XObject::isGenerator() const { return type() == XType::GENERATOR; }
    bool XObject::isStructDef() const { return type() == XType::STRUCT_DEF; }
    bool XObject::isInstance() const { return type() == XType::INSTANCE; }
    bool XObject::isModule() const { return type() == XType::MODULE; }

    // ========================================================================
    // Payload access (unchecked — caller must verify type)
    // ========================================================================

    bool XObject::isNativeFn() const {
    return type() == XType::NATIVE_FN;
    }

    const XNativeFunction &XObject::asNativeFn() const {
        return *static_cast<XNativeFunction*>(data_->payload);
    }

    XNativeFunction &XObject::asNativeFnMut() {
        return *static_cast<XNativeFunction*>(data_->payload);
    }
    int64_t XObject::asInt() const
    {
        return *static_cast<int64_t *>(data_->payload);
    }

    double XObject::asFloat() const
    {
        return *static_cast<double *>(data_->payload);
    }

    const XComplex &XObject::asComplex() const
    {
        return *static_cast<XComplex *>(data_->payload);
    }

    double XObject::asNumber() const
    {
        // Backward compat: returns double for INT or FLOAT
        if (type() == XType::INT)
            return static_cast<double>(asInt());
        return *static_cast<double *>(data_->payload);
    }

    bool XObject::asBool() const
    {
        return *static_cast<bool *>(data_->payload);
    }

    const std::string &XObject::asString() const
    {
        return *static_cast<std::string *>(data_->payload);
    }

    std::string &XObject::asStringMut()
    {
        return *static_cast<std::string *>(data_->payload);
    }

    const XList &XObject::asList() const
    {
        return *static_cast<XList *>(data_->payload);
    }

    XList &XObject::asListMut()
    {
        return *static_cast<XList *>(data_->payload);
    }

    const XTuple &XObject::asTuple() const
    {
        return *static_cast<XTuple *>(data_->payload);
    }

    const XSet &XObject::asSet() const
    {
        return *static_cast<XSet *>(data_->payload);
    }

    XSet &XObject::asSetMut()
    {
        return *static_cast<XSet *>(data_->payload);
    }

    const XSet &XObject::asFrozenSet() const
    {
        return *static_cast<XSet *>(data_->payload);
    }

    const XMap &XObject::asMap() const
    {
        return *static_cast<XMap *>(data_->payload);
    }

    XMap &XObject::asMapMut()
    {
        return *static_cast<XMap *>(data_->payload);
    }

    const XFunction &XObject::asFunction() const
    {
        return *static_cast<XFunction *>(data_->payload);
    }

    const XEnum &XObject::asEnum() const
    {
        return *static_cast<XEnum *>(data_->payload);
    }

    const XBytes &XObject::asBytes() const
    {
        return *static_cast<XBytes *>(data_->payload);
    }

    XBytes &XObject::asBytesMut()
    {
        return *static_cast<XBytes *>(data_->payload);
    }

    const XGenerator &XObject::asGenerator() const
    {
        return *static_cast<XGenerator *>(data_->payload);
    }

    XGenerator &XObject::asGeneratorMut()
    {
        return *static_cast<XGenerator *>(data_->payload);
    }

    const XStructDef &XObject::asStructDef() const
    {
        return **static_cast<std::shared_ptr<XStructDef> *>(data_->payload);
    }

    std::shared_ptr<XStructDef> XObject::asStructDefShared() const
    {
        return *static_cast<std::shared_ptr<XStructDef> *>(data_->payload);
    }

    const XInstance &XObject::asInstance() const
    {
        return *static_cast<XInstance *>(data_->payload);
    }

    XInstance &XObject::asInstanceMut()
    {
        return *static_cast<XInstance *>(data_->payload);
    }

    const XModule &XObject::asModule() const
    {
        return **static_cast<std::shared_ptr<XModule> *>(data_->payload);
    }

    XModule &XObject::asModuleMut()
    {
        return **static_cast<std::shared_ptr<XModule> *>(data_->payload);
    }

    std::shared_ptr<XModule> XObject::asModuleShared() const
    {
        return *static_cast<std::shared_ptr<XModule> *>(data_->payload);
    }

    // ========================================================================
    // Truthiness
    // ========================================================================

    bool XObject::truthy() const
    {
        switch (type())
        {
        case XType::NONE:
            return false;
        case XType::BOOL:
            return asBool();
        case XType::INT:
            return asInt() != 0;
        case XType::FLOAT:
            return asFloat() != 0.0;
        case XType::COMPLEX:
            return asComplex().real != 0.0 || asComplex().imag != 0.0;
        case XType::STRING:
            return !asString().empty();
        case XType::LIST:
            return !asList().empty();
        case XType::TUPLE:
            return !asTuple().empty();
        case XType::SET:
            return !asSet().empty();
        case XType::FROZEN_SET:
            return !asFrozenSet().empty();
        case XType::MAP:
            return !asMap().empty();
        case XType::FUNCTION:
            return true;
        case XType::ENUM:
            return true; // enums are always truthy
        case XType::BYTES:
            return !asBytes().data.empty();
        case XType::GENERATOR:
            return true; // generators are always truthy
        case XType::STRUCT_DEF:
            return true; // struct definitions are always truthy
        case XType::INSTANCE:
            return true; // instances are always truthy
        case XType::MODULE:
        case XType::NATIVE_FN:
            return true;
        }
        return false;
    }

    // ========================================================================
    // Deep clone
    // ========================================================================

    XObject XObject::clone() const
    {
        std::unordered_map<const void *, XObject> memo;
        return clone(memo);
    }

    XObject XObject::clone(std::unordered_map<const void *, XObject> &memo) const
    {
        if (!rawData())
            return makeNone();

        auto it = memo.find(rawData());
        if (it != memo.end())
            return it->second;

        switch (type())
        {
        case XType::NONE:
            return makeNone();
        case XType::INT:
            return makeInt(asInt());
        case XType::FLOAT:
            return makeFloat(asFloat());
        case XType::COMPLEX:
            return makeComplex(asComplex());
        case XType::BOOL:
            return makeBool(asBool());
        case XType::STRING:
            return makeString(asString());
        case XType::LIST:
        {
            XList snap;
            {
                auto lk = lock();
                snap = asList();
            }
            XObject cloned = makeList();
            memo[rawData()] = cloned;
            cloned.asListMut().reserve(snap.size());
            for (const auto &elem : snap)
            {
                cloned.asListMut().push_back(elem.clone(memo));
            }
            return cloned;
        }
        case XType::TUPLE:
        {
            XObject cloned = makeTuple(XTuple{});
            memo[rawData()] = cloned;
            auto *tupPayload = static_cast<XTuple *>(cloned.rawData()->payload);
            tupPayload->reserve(asTuple().size());
            for (const auto &elem : asTuple())
            {
                tupPayload->push_back(elem.clone(memo));
            }
            return cloned;
        }
        case XType::SET:
        {
            std::vector<XObject> snap;
            {
                auto lk = lock();
                snap = asSet().elements();
            }
            XObject cloned = makeSet();
            memo[rawData()] = cloned;
            for (const auto &elem : snap)
            {
                cloned.asSetMut().add(elem.clone(memo));
            }
            return cloned;
        }
        case XType::FROZEN_SET:
        {
            XObject cloned = makeFrozenSet();
            memo[rawData()] = cloned;
            auto *setPayload = static_cast<XSet *>(cloned.rawData()->payload);
            for (const auto &elem : asFrozenSet().elements())
            {
                setPayload->add(elem.clone(memo));
            }
            return cloned;
        }
        case XType::MAP:
        {
            std::vector<std::pair<XObject, XObject>> snap;
            {
                auto lk = lock();
                snap = asMap().entries();
            }
            XObject cloned = makeMap();
            memo[rawData()] = cloned;
            for (const auto &kv : snap)
            {
                cloned.asMapMut().set(kv.first.clone(memo), kv.second.clone(memo));
            }
            return cloned;
        }
        case XType::FUNCTION:
        {
            const auto &fn = asFunction();
            XObject cloned = makeFunction(fn.name, fn.params, fn.body, fn.closureEnv);
            memo[rawData()] = cloned;
            auto &dst = const_cast<XFunction &>(cloned.asFunction());
            dst.owningProgram = fn.owningProgram;
            dst.defaults = fn.defaults;
            dst.isVariadic = fn.isVariadic;
            dst.variadicName = fn.variadicName;
            dst.lambdaSingleExpr = fn.lambdaSingleExpr;
            dst.isGenerator = fn.isGenerator;
            dst.isAsync = fn.isAsync;
            dst.typeAnnotations = fn.typeAnnotations;
            dst.nativeImpl = fn.nativeImpl;
            dst.overloads.reserve(fn.overloads.size());
            for (const auto &ov : fn.overloads)
                dst.overloads.push_back(ov.clone(memo));
            return cloned;
        }
        case XType::ENUM:
        {
            XEnum cloned = asEnum();
            return makeEnum(std::move(cloned));
        }
        case XType::BYTES:
        {
            XBytes cloned(asBytes().data);
            return makeBytes(std::move(cloned));
        }
        case XType::GENERATOR:
            // Generators are not cloneable (shared state) — return as-is (ref counted)
            return *this;
        case XType::STRUCT_DEF:
            // Struct defs are shared — return as-is (ref counted shared_ptr)
            return *this;
        case XType::INSTANCE:
        {
            std::string tname;
            std::shared_ptr<XStructDef> sdef;
            std::unordered_map<std::string, XObject> fieldsSnap;
            {
                auto lk = lock();
                const auto &inst = asInstance();
                tname = inst.typeName;
                sdef = inst.structDef;
                fieldsSnap = inst.fields;
            }
            XObject cloned = makeInstance(XInstance(tname, sdef));
            memo[rawData()] = cloned;
            for (const auto &[k, v] : fieldsSnap)
                cloned.asInstanceMut().fields[k] = v.clone(memo);
            return cloned;
        }
        case XType::MODULE:
        case XType::NATIVE_FN:
            // Modules and native functions are shared — return as-is
            return *this;
        }
        return makeNone();
    }

    // ========================================================================
    // toString — string representation for print / interpolation
    // ========================================================================

    std::string XObject::toString() const
    {
        std::unordered_set<const void *> visited;
        return toString(visited);
    }

    std::string XObject::toString(std::unordered_set<const void *> &visited) const
    {
        switch (type())
        {
        case XType::NONE:
            return "none";

        case XType::INT:
            return std::to_string(asInt());

        case XType::FLOAT:
        {
            double val = asFloat();
            // Print whole-number floats without decimal point,
            // but only if they fit in long long range
            if (val == std::floor(val) && std::isfinite(val) &&
                val >= static_cast<double>(std::numeric_limits<long long>::min()) &&
                val <= static_cast<double>(std::numeric_limits<long long>::max()))
            {
                long long intVal = static_cast<long long>(val);
                return std::to_string(intVal);
            }
            std::ostringstream oss;
            oss << val;
            return oss.str();
        }

        case XType::COMPLEX:
        {
            const XComplex &c = asComplex();
            std::ostringstream oss;
            oss << "(";
            // Always print real part
            if (c.real == std::floor(c.real) && std::isfinite(c.real) &&
                c.real >= static_cast<double>(std::numeric_limits<long long>::min()) &&
                c.real <= static_cast<double>(std::numeric_limits<long long>::max()))
                oss << static_cast<long long>(c.real);
            else
                oss << c.real;
            // Print sign + imaginary part
            if (c.imag >= 0.0)
                oss << "+";
            if (c.imag == std::floor(c.imag) && std::isfinite(c.imag) &&
                c.imag >= static_cast<double>(std::numeric_limits<long long>::min()) &&
                c.imag <= static_cast<double>(std::numeric_limits<long long>::max()))
                oss << static_cast<long long>(c.imag);
            else
                oss << c.imag;
            oss << "i)";
            return oss.str();
        }

        case XType::BOOL:
            return asBool() ? "true" : "false";

        case XType::STRING:
            return asString();

        case XType::LIST:
        {
            if (visited.count(rawData()))
                return "[...]";
            visited.insert(rawData());
            struct Guard {
                std::unordered_set<const void *> &s;
                const void *p;
                ~Guard() { s.erase(p); }
            } guard{visited, rawData()};

            std::ostringstream oss;
            oss << "[";
            XList list;
            {
                auto lk = lock();
                list = asList();
            }
            for (size_t i = 0; i < list.size(); i++)
            {
                if (i > 0)
                    oss << ", ";
                if (list[i].isString())
                    oss << "\"" << list[i].asString() << "\"";
                else
                    oss << list[i].toString(visited);
            }
            oss << "]";
            return oss.str();
        }

        case XType::TUPLE:
        {
            if (visited.count(rawData()))
                return "[...]";
            visited.insert(rawData());
            struct Guard {
                std::unordered_set<const void *> &s;
                const void *p;
                ~Guard() { s.erase(p); }
            } guard{visited, rawData()};

            std::ostringstream oss;
            oss << "(";
            const auto &tup = asTuple();
            for (size_t i = 0; i < tup.size(); i++)
            {
                if (i > 0)
                    oss << ", ";
                if (tup[i].isString())
                    oss << "\"" << tup[i].asString() << "\"";
                else
                    oss << tup[i].toString(visited);
            }
            if (tup.size() == 1)
                oss << ","; // trailing comma for single-element tuple
            oss << ")";
            return oss.str();
        }

        case XType::SET:
        {
            std::vector<XObject> elems;
            {
                auto lk = lock();
                if (asSet().empty())
                    return "set()";
                elems = asSet().elements();
            }
            if (visited.count(rawData()))
                return "[...]";
            visited.insert(rawData());
            struct Guard {
                std::unordered_set<const void *> &s;
                const void *p;
                ~Guard() { s.erase(p); }
            } guard{visited, rawData()};

            std::ostringstream oss;
            oss << "{";
            for (size_t i = 0; i < elems.size(); i++)
            {
                if (i > 0)
                    oss << ", ";
                if (elems[i].isString())
                    oss << "\"" << elems[i].asString() << "\"";
                else
                    oss << elems[i].toString(visited);
            }
            oss << "}";
            return oss.str();
        }

        case XType::FROZEN_SET:
        {
            if (asFrozenSet().empty())
                return "<>";
            if (visited.count(rawData()))
                return "[...]";
            visited.insert(rawData());
            struct Guard {
                std::unordered_set<const void *> &s;
                const void *p;
                ~Guard() { s.erase(p); }
            } guard{visited, rawData()};

            std::ostringstream oss;
            oss << "<";
            auto elems = asFrozenSet().elements();
            for (size_t i = 0; i < elems.size(); i++)
            {
                if (i > 0)
                    oss << ", ";
                if (elems[i].isString())
                    oss << "\"" << elems[i].asString() << "\"";
                else
                    oss << elems[i].toString(visited);
            }
            oss << ">";
            return oss.str();
        }

        case XType::MAP:
        {
            if (visited.count(rawData()))
                return "[...]";
            visited.insert(rawData());
            struct Guard {
                std::unordered_set<const void *> &s;
                const void *p;
                ~Guard() { s.erase(p); }
            } guard{visited, rawData()};

            std::vector<std::pair<XObject, XObject>> entriesSnap;
            {
                auto lk = lock();
                entriesSnap = asMap().entries();
            }
            std::ostringstream oss;
            oss << "{";
            for (size_t i = 0; i < entriesSnap.size(); i++)
            {
                if (i > 0)
                    oss << ", ";
                // Show key: strings without quotes (identifier-like), others as toString
                if (entriesSnap[i].first.isString())
                    oss << entriesSnap[i].first.asString();
                else
                    oss << entriesSnap[i].first.toString(visited);
                oss << ": ";
                // Show value: strings with quotes
                if (entriesSnap[i].second.isString())
                    oss << "\"" << entriesSnap[i].second.asString() << "\"";
                else
                    oss << entriesSnap[i].second.toString(visited);
            }
            oss << "}";
            return oss.str();
        }

        case XType::FUNCTION:
            return "<fn " + asFunction().name + ">";

        case XType::ENUM:
        {
            const auto &e = asEnum();
            std::ostringstream oss;
            oss << "<enum " << e.name << ": ";
            for (size_t i = 0; i < e.memberNames.size(); i++)
            {
                if (i > 0)
                    oss << ", ";
                oss << e.memberNames[i];
            }
            oss << ">";
            return oss.str();
        }

        case XType::BYTES:
        {
            const auto &b = asBytes().data;
            std::ostringstream oss;
            oss << "b\"";
            for (uint8_t byte : b)
            {
                if (byte >= 32 && byte < 127 && byte != '"' && byte != '\\')
                    oss << static_cast<char>(byte);
                else
                {
                    oss << "\\x";
                    const char hex[] = "0123456789abcdef";
                    oss << hex[byte >> 4] << hex[byte & 0xF];
                }
            }
            oss << "\"";
            return oss.str();
        }

        case XType::GENERATOR:
            return "<generator " + asGenerator().fnName + ">";

        case XType::STRUCT_DEF:
            return "<struct " + asStructDef().name + ">";

        case XType::INSTANCE:
        {
            if (visited.count(rawData()))
                return "[...]";
            visited.insert(rawData());
            struct Guard {
                std::unordered_set<const void *> &s;
                const void *p;
                ~Guard() { s.erase(p); }
            } guard{visited, rawData()};

            std::string typeName;
            std::shared_ptr<XStructDef> sdef;
            std::unordered_map<std::string, XObject> fieldsSnap;
            {
                auto lk = lock();
                const auto &inst = asInstance();
                typeName = inst.typeName;
                sdef = inst.structDef;
                fieldsSnap = inst.fields;
            }
            std::ostringstream oss;
            oss << typeName << "(";
            // Default print format: StructName(field1=val1, field2=val2)
            const auto &def = *sdef;
            bool first = true;
            for (const auto &fi : def.fields)
            {
                auto it = fieldsSnap.find(fi.name);
                if (it != fieldsSnap.end())
                {
                    if (!first)
                        oss << ", ";
                    first = false;
                    oss << fi.name << "=";
                    if (it->second.isString())
                        oss << "\"" << it->second.asString() << "\"";
                    else
                        oss << it->second.toString(visited);
                }
            }
            oss << ")";
            return oss.str();
        }

        case XType::MODULE:
        {
            const XModule &mod = asModule();
            return "<module " + mod.qualifiedName() + ">";
        }
        case XType::NATIVE_FN:
        {
            return "<native_fn " + asNativeFn().name + ">";
        }
        }

        return "unknown";
    }

    // ========================================================================
    // Equality
    // ========================================================================

    bool XObject::equals(const XObject &other) const
    {
        VisitedEqualsSet visited;
        return equals(other, visited);
    }

    bool XObject::equals(const XObject &other, VisitedEqualsSet &visited) const
    {
        // For non-container, non-floating-point types, same pointer implies equality
        // (FLOAT/COMPLEX must still check IEEE 754 NaN != NaN)
        if (data_ == other.data_)
        {
            if (type() != XType::LIST && type() != XType::TUPLE &&
                type() != XType::MAP && type() != XType::SET &&
                type() != XType::FROZEN_SET && type() != XType::INSTANCE &&
                type() != XType::FLOAT && type() != XType::COMPLEX)
            {
                return true;
            }
        }

        // Numeric cross-type equality: int == float, int == complex, float == complex
        if (isNumeric() && other.isNumeric())
        {
            // Both int: exact 64-bit integer comparison (no double precision loss)
            if (isInt() && other.isInt())
                return asInt() == other.asInt();

            // If either is complex, compare as complex
            if (isComplex() || other.isComplex())
            {
                if (isComplex() && other.isComplex())
                    return asComplex() == other.asComplex();
                const XComplex &c = isComplex() ? asComplex() : other.asComplex();
                const XObject &nonC = isComplex() ? other : *this;
                if (c.imag != 0.0)
                    return false;
                if (nonC.isFloat())
                    return c.real == nonC.asFloat();
                // int vs complex(real, 0): exact comparison without losing precision on int64_t
                if (std::isnan(c.real) || c.real >= 9223372036854775808.0 || c.real < -9223372036854775808.0)
                    return false;
                double di = std::trunc(c.real);
                if (c.real != di)
                    return false;
                return nonC.asInt() == static_cast<int64_t>(di);
            }
            // Both float: exact double comparison
            if (isFloat() && other.isFloat())
                return asFloat() == other.asFloat();

            // Mixed int and float: exact comparison without losing precision on int64_t
            int64_t i = isInt() ? asInt() : other.asInt();
            double d = isFloat() ? asFloat() : other.asFloat();
            if (std::isnan(d) || d >= 9223372036854775808.0 || d < -9223372036854775808.0)
                return false;
            double di = std::trunc(d);
            if (d != di)
                return false;
            return i == static_cast<int64_t>(di);
        }

        // Different types are never equal (except numeric cross-type handled above)
        if (type() != other.type())
            return false;

        switch (type())
        {
        case XType::NONE:
            return true; // none == none
        case XType::INT:
            return asInt() == other.asInt();
        case XType::FLOAT:
            return asFloat() == other.asFloat();
        case XType::COMPLEX:
            return asComplex() == other.asComplex();
        case XType::BOOL:
            return asBool() == other.asBool();
        case XType::STRING:
            return asString() == other.asString();
        case XType::LIST:
        {
            const void *p1 = std::min((const void *)rawData(), (const void *)other.rawData());
            const void *p2 = std::max((const void *)rawData(), (const void *)other.rawData());
            if (visited.count({p1, p2}))
            {
                throw ValueError("cannot compare cyclic structures: circular reference detected", 0);
            }
            visited.insert({p1, p2});
            struct Guard {
                VisitedEqualsSet &s;
                std::pair<const void *, const void *> p;
                ~Guard() { s.erase(p); }
            } guard{visited, {p1, p2}};

            XList a, b;
            {
                auto lk = lock();
                a = asList();
            }
            {
                auto lk = other.lock();
                b = other.asList();
            }
            if (a.size() != b.size())
                return false;
            for (size_t i = 0; i < a.size(); i++)
            {
                if (!a[i].equals(b[i], visited))
                    return false;
            }
            return true;
        }
        case XType::TUPLE:
        {
            const void *p1 = std::min((const void *)rawData(), (const void *)other.rawData());
            const void *p2 = std::max((const void *)rawData(), (const void *)other.rawData());
            if (visited.count({p1, p2}))
            {
                throw ValueError("cannot compare cyclic structures: circular reference detected", 0);
            }
            visited.insert({p1, p2});
            struct Guard {
                VisitedEqualsSet &s;
                std::pair<const void *, const void *> p;
                ~Guard() { s.erase(p); }
            } guard{visited, {p1, p2}};

            const auto &a = asTuple();
            const auto &b = other.asTuple();
            if (a.size() != b.size())
                return false;
            for (size_t i = 0; i < a.size(); i++)
            {
                if (!a[i].equals(b[i], visited))
                    return false;
            }
            return true;
        }
        case XType::SET:
        {
            const void *p1 = std::min((const void *)rawData(), (const void *)other.rawData());
            const void *p2 = std::max((const void *)rawData(), (const void *)other.rawData());
            if (visited.count({p1, p2}))
            {
                throw ValueError("cannot compare cyclic structures: circular reference detected", 0);
            }
            visited.insert({p1, p2});
            struct Guard {
                VisitedEqualsSet &s;
                std::pair<const void *, const void *> p;
                ~Guard() { s.erase(p); }
            } guard{visited, {p1, p2}};

            std::vector<XObject> aElems;
            size_t bSize = 0;
            {
                auto lk = lock();
                aElems = asSet().elements();
            }
            {
                auto lk = other.lock();
                bSize = other.asSet().size();
            }
            if (aElems.size() != bSize)
                return false;
            for (const auto &elem : aElems)
            {
                auto lk = other.lock();
                if (!other.asSet().has(elem))
                    return false;
            }
            return true;
        }
        case XType::FROZEN_SET:
        {
            const void *p1 = std::min((const void *)rawData(), (const void *)other.rawData());
            const void *p2 = std::max((const void *)rawData(), (const void *)other.rawData());
            if (visited.count({p1, p2}))
            {
                throw ValueError("cannot compare cyclic structures: circular reference detected", 0);
            }
            visited.insert({p1, p2});
            struct Guard {
                VisitedEqualsSet &s;
                std::pair<const void *, const void *> p;
                ~Guard() { s.erase(p); }
            } guard{visited, {p1, p2}};

            const auto &a = asFrozenSet();
            const auto &b = other.asFrozenSet();
            if (a.size() != b.size())
                return false;
            for (const auto &elem : a.elements())
            {
                if (!b.has(elem))
                    return false;
            }
            return true;
        }
        case XType::MAP:
        {
            const void *p1 = std::min((const void *)rawData(), (const void *)other.rawData());
            const void *p2 = std::max((const void *)rawData(), (const void *)other.rawData());
            if (visited.count({p1, p2}))
            {
                throw ValueError("cannot compare cyclic structures: circular reference detected", 0);
            }
            visited.insert({p1, p2});
            struct Guard {
                VisitedEqualsSet &s;
                std::pair<const void *, const void *> p;
                ~Guard() { s.erase(p); }
            } guard{visited, {p1, p2}};

            std::vector<std::pair<XObject, XObject>> aEntries;
            size_t bSize = 0;
            {
                auto lk = lock();
                aEntries = asMap().entries();
            }
            {
                auto lk = other.lock();
                bSize = other.asMap().size();
            }
            if (aEntries.size() != bSize)
                return false;
            for (const auto &kv : aEntries)
            {
                XObject bVal;
                bool found = false;
                {
                    auto lk = other.lock();
                    const XObject *p = other.asMap().get(kv.first);
                    if (p)
                    {
                        bVal = *p;
                        found = true;
                    }
                }
                if (!found || !kv.second.equals(bVal, visited))
                    return false;
            }
            return true;
        }
        case XType::FUNCTION:
            // Functions are equal only if they are the same object (already handled above)
            return false;
        case XType::ENUM:
            // Enum equality: same name and same members
            return asEnum().name == other.asEnum().name;
        case XType::BYTES:
            return asBytes().data == other.asBytes().data;
        case XType::GENERATOR:
            // Generators are equal only if same object (already handled above)
            return false;
        case XType::STRUCT_DEF:
            // Struct defs are equal only if same definition
            return asStructDef().name == other.asStructDef().name;
        case XType::INSTANCE:
        {
            const void *p1 = std::min((const void *)rawData(), (const void *)other.rawData());
            const void *p2 = std::max((const void *)rawData(), (const void *)other.rawData());
            if (visited.count({p1, p2}))
            {
                throw ValueError("cannot compare cyclic structures: circular reference detected", 0);
            }
            visited.insert({p1, p2});
            struct Guard {
                VisitedEqualsSet &s;
                std::pair<const void *, const void *> p;
                ~Guard() { s.erase(p); }
            } guard{visited, {p1, p2}};

            // Field-by-field comparison: same type + same field values
            std::string aType, bType;
            std::unordered_map<std::string, XObject> aFields, bFields;
            {
                auto lk = lock();
                const auto &a = asInstance();
                aType = a.typeName;
                aFields = a.fields;
            }
            {
                auto lk = other.lock();
                const auto &b = other.asInstance();
                bType = b.typeName;
                bFields = b.fields;
            }
            if (aType != bType)
                return false;
            if (aFields.size() != bFields.size())
                return false;
            for (const auto &[key, val] : aFields)
            {
                auto it = bFields.find(key);
                if (it == bFields.end() || !val.equals(it->second, visited))
                    return false;
            }
            return true;
        }
        case XType::MODULE:
        case XType::NATIVE_FN:
            return rawData() == other.rawData();
        }
        return false;
    }

    // ========================================================================
    // Debug: ref count
    // ========================================================================

    uint32_t XObject::refCount() const
    {
        return data_ ? data_->refCount.load(std::memory_order_relaxed) : 0;
    }

    // ========================================================================
    // Hash support
    // ========================================================================

    // Global instance hash callback — set by Interpreter
    static std::atomic<InstanceHashCallback> g_instanceHashCallback{nullptr};

    void setInstanceHashCallback(InstanceHashCallback cb) { g_instanceHashCallback.store(cb, std::memory_order_release); }
    InstanceHashCallback getInstanceHashCallback() { return g_instanceHashCallback.load(std::memory_order_acquire); }

    bool xobjectContains(const XObject &container, const XObject &elem, int line, const char *callerName)
    {
        if (container.isString())
        {
            if (!elem.isString())
                throw TypeError(std::string(callerName) + " on string expects a string argument", line);
            return container.asString().find(elem.asString()) != std::string::npos;
        }
        if (container.isSet())
            return container.asSet().has(elem);
        if (container.isFrozenSet())
            return container.asFrozenSet().has(elem);
        if (container.isMap())
            return container.asMap().has(elem);
        if (container.isList())
        {
            for (const auto &item : container.asList())
            {
                try
                {
                    if (item.equals(elem))
                        return true;
                }
                catch (const ValueError &ve)
                {
                    throw ValueError(ve.detail(), line);
                }
            }
            return false;
        }
        if (container.isTuple())
        {
            for (const auto &item : container.asTuple())
            {
                try
                {
                    if (item.equals(elem))
                        return true;
                }
                catch (const ValueError &ve)
                {
                    throw ValueError(ve.detail(), line);
                }
            }
            return false;
        }
        throw TypeError(std::string(callerName) + " expects a string, list, tuple, set, frozen_set, or map, got " +
                            std::string(xtype_name(container.type())),
                        line);
    }

    bool isHashable(const XObject &obj)
    {
        switch (obj.type())
        {
        case XType::NONE:
        case XType::INT:
        case XType::FLOAT:
        case XType::COMPLEX:
        case XType::BOOL:
        case XType::STRING:
            return true;
        case XType::TUPLE:
        {
            for (const auto &elem : obj.asTuple())
            {
                if (!isHashable(elem))
                    return false;
            }
            return true;
        }
        case XType::FROZEN_SET:
        {
            for (const auto &elem : obj.asFrozenSet().elements())
            {
                if (!isHashable(elem))
                    return false;
            }
            return true;
        }
        case XType::BYTES:
            return true;
        case XType::INSTANCE:
        {
            // Instance is hashable if it's frozen (object-immutable) AND has __hash__
            const auto &inst = obj.asInstance();
            if (!inst.frozen)
                return false;
            if (!inst.structDef)
                return false;
            auto mi = inst.structDef->findMethod("__hash__");
            return mi != nullptr;
        }
        default:
            return false;
        }
    }

    size_t hashXObject(const XObject &obj, hash::HashFn hashFn)
    {
        switch (obj.type())
        {
        case XType::NONE:
        {
            const char marker[] = "__xell_none__";
            return hashFn(marker, sizeof(marker) - 1);
        }
        case XType::INT:
        {
            // Use specialized integer hash for default algo
            if (hashFn == hash::fnv1a)
                return hash::hash_int(obj.asInt());
            int64_t val = obj.asInt();
            return hashFn(&val, sizeof(val));
        }
        case XType::FLOAT:
        {
            double val = obj.asFloat();
            // If float is an exact integer in int64_t range, hash identically to INT
            // so that 1 == 1.0 preserves the hash/equality contract.
            if (!std::isnan(val) && val >= -9223372036854775808.0 &&
                val < 9223372036854775808.0 && val == std::trunc(val))
            {
                int64_t iv = static_cast<int64_t>(val);
                if (hashFn == hash::fnv1a)
                    return hash::hash_int(iv);
                return hashFn(&iv, sizeof(iv));
            }
            if (hashFn == hash::fnv1a)
                return hash::hash_float(val);
            if (val == 0.0)
                val = 0.0; // normalize -0.0
            return hashFn(&val, sizeof(val));
        }
        case XType::COMPLEX:
        {
            const auto &c = obj.asComplex();
            if (c.imag == 0.0)
                return hashXObject(XObject::makeFloat(c.real), hashFn);
            double parts[2] = {c.real == 0.0 ? 0.0 : c.real, c.imag};
            return hashFn(parts, sizeof(parts));
        }
        case XType::BOOL:
        {
            uint8_t b = obj.asBool() ? 1 : 0;
            return hashFn(&b, 1);
        }
        case XType::STRING:
            return hashFn(obj.asString().c_str(), obj.asString().size());
        case XType::TUPLE:
        {
            const char seed[] = "__xell_tuple__";
            size_t h = hashFn(seed, sizeof(seed) - 1);
            for (const auto &elem : obj.asTuple())
            {
                h = hash::hash_combine(h, hashXObject(elem, hashFn));
            }
            return h;
        }
        case XType::FROZEN_SET:
        {
            // Order-independent hash: XOR all element hashes
            // (XOR is commutative + associative → order doesn't matter)
            const char seed[] = "__xell_fset__";
            size_t h = hashFn(seed, sizeof(seed) - 1);
            for (const auto &elem : obj.asFrozenSet().elements())
            {
                h ^= hashXObject(elem, hashFn);
            }
            return h;
        }
        case XType::BYTES:
        {
            const auto &b = obj.asBytes().data;
            return hashFn(b.data(), b.size());
        }
        case XType::INSTANCE:
        {
            // Call __hash__ via the interpreter callback
            auto cb = getInstanceHashCallback();
            if (cb)
            {
                int64_t hashVal = 0;
                if (cb(obj, hashVal))
                    return static_cast<size_t>(hashVal);
            }
            throw HashError("cannot hash instance of '" + obj.asInstance().typeName +
                                "' (no __hash__ method or instance is not frozen)",
                            0);
        }
        default:
            throw HashError("cannot hash mutable type '" +
                                std::string(xtype_name(obj.type())) + "'",
                            0);
        }
    }

    size_t XObjectHash::operator()(const XObject &obj) const
    {
        return hashXObject(obj, hash::fnv1a);
    }

    bool XObjectEqual::operator()(const XObject &a, const XObject &b) const
    {
        return a.equals(b);
    }

} // namespace xell
