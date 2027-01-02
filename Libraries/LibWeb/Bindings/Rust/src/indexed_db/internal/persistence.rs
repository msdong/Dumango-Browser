/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Keeps the databases of a window's agent in the profile, the way the browser process keeps its Cache Storage: one
//! entry per database in the storage area of the storage key, holding the database's name, version, object stores,
//! indexes and records. A storage key's databases are loaded when its script first touches IndexedDB, and a database
//! is stored again shortly after a transaction that may have changed it committed, or removed once it is deleted.
//! The browser process decides where the area lives: private windows and the banking window keep it in memory.

use core::cell::RefCell;
use core::ffi::c_void;
use std::rc::Rc;

use ak::{Base64Alphabet, LastChunkHandling, Utf16String, decode_base64, encode_base64};
use libjs_rust::api::Vm;

use crate::bindings::environment_settings_object::CppEnvironmentSettingsObject;
use crate::indexed_db::idb_record::{IndexRecord, ObjectStoreRecord};
use crate::indexed_db::internal::algorithms::KeyPath;
use crate::indexed_db::internal::database::{Database, DatabaseRef};
use crate::indexed_db::internal::index::Index;
use crate::indexed_db::internal::key::{Key, KeyType, KeyValue, MAXIMUM_KEY_DEPTH};
use crate::indexed_db::internal::object_store::ObjectStore;
use crate::indexed_db::internal::storage::storage;
use crate::storage_api::storage_key::StorageKey;

unsafe extern "C" {
    fn web_indexed_db_load_persisted_databases(
        environment: *mut c_void,
        key: usize,
        ctx: *mut c_void,
        on_database: unsafe extern "C" fn(*mut c_void, usize, usize),
    );
    fn web_indexed_db_store_persisted_database(key: usize, name: usize, value: usize);
    fn web_indexed_db_schedule_storing_databases();
}

const FORMAT: &[u8] = b"DUMANGO-IDB-1";

// NB: A larger database stays in memory only, as a larger cache does, so storing it does not hold up the browser.
const MAXIMUM_STORED_LENGTH: usize = 64 * 1024 * 1024;

thread_local! {
    static LOADED_KEYS: RefCell<Vec<String>> = const { RefCell::new(Vec::new()) };
    static CHANGED_DATABASES: RefCell<Vec<(StorageKey, Utf16String)>> = const { RefCell::new(Vec::new()) };
}

unsafe extern "C" fn on_persisted_database(ctx: *mut c_void, name: usize, value: usize) {
    // SAFETY: ctx is the list of the caller, and LibWeb lends the strings for the call.
    unsafe {
        let databases = &mut *ctx.cast::<Vec<(Utf16String, Utf16String)>>();
        databases.push((Utf16String::from_raw_borrowed(name), Utf16String::from_raw_borrowed(value)));
    }
}

/// Loads the databases the profile keeps for the storage key, once per agent.
pub(crate) fn load_persisted_databases(vm: &Vm, environment: &CppEnvironmentSettingsObject, key: &StorageKey) {
    let key_string = key.to_key_string();
    let already_loaded = LOADED_KEYS.with_borrow_mut(|keys| {
        if keys.contains(&key_string) {
            return true;
        }
        keys.push(key_string.clone());
        false
    });
    if already_loaded {
        return;
    }

    let mut stored: Vec<(Utf16String, Utf16String)> = Vec::new();
    let key_string = Utf16String::from_utf8(&key_string);
    // SAFETY: The environment is live, the key is lent for the call, and the list outlives it.
    unsafe {
        web_indexed_db_load_persisted_databases(
            environment.as_ptr(),
            key_string.raw_identity(),
            (&raw mut stored).cast(),
            on_persisted_database,
        );
    }

    for (name, value) in stored {
        if Database::for_key_and_name(vm, key, &name).is_some() {
            continue;
        }
        let decoded = decode_base64(value.as_units(), Base64Alphabet::Base64, LastChunkHandling::Strict, None);
        if decoded.error.is_some() {
            continue;
        }
        let mut reader = Reader { bytes: &decoded.bytes, position: 0 };
        // NB: A database the profile kept in a form this build does not read is left out, not half loaded.
        let _ = read_database(vm, &mut reader, key, &name);
    }
}

/// Notes that a database may have changed or was deleted, so that it is stored again shortly.
pub(crate) fn database_changed(key: &StorageKey, name: &Utf16String) {
    let is_new = CHANGED_DATABASES.with_borrow_mut(|changed| {
        if changed.iter().any(|(changed_key, changed_name)| changed_key == key && changed_name == name) {
            return false;
        }
        changed.push((key.clone(), name.clone()));
        true
    });
    if is_new {
        // SAFETY: The call only starts LibWeb's timer.
        unsafe { web_indexed_db_schedule_storing_databases() };
    }
}

/// Notes that the database a transaction committed to may have changed.
pub(crate) fn database_changed_by_transaction(vm: &Vm, database: DatabaseRef) {
    if let Some(key) = storage(vm).key_of_database(database) {
        database_changed(&key, &database.name());
    }
}

/// Stores the databases that changed since they were last stored, and removes those that were deleted.
pub(crate) fn store_changed_databases(vm: &Vm) {
    let changed = CHANGED_DATABASES.with_borrow_mut(core::mem::take);
    for (key, name) in changed {
        let key_string = Utf16String::from_utf8(&key.to_key_string());
        let Some(database) = Database::for_key_and_name(vm, &key, &name) else {
            // SAFETY: The strings are lent for the call.
            unsafe { web_indexed_db_store_persisted_database(key_string.raw_identity(), name.raw_identity(), 0) };
            continue;
        };
        let mut writer = Writer { bytes: Vec::new() };
        write_database(vm, &mut writer, database);
        if writer.bytes.len() > MAXIMUM_STORED_LENGTH {
            continue;
        }
        let value = encode_base64(&writer.bytes, Base64Alphabet::Base64, false);
        // SAFETY: The strings are lent for the call.
        unsafe {
            web_indexed_db_store_persisted_database(key_string.raw_identity(), name.raw_identity(), value.raw_identity())
        };
    }
}

struct Writer {
    bytes: Vec<u8>,
}

impl Writer {
    fn u8(&mut self, value: u8) {
        self.bytes.push(value);
    }

    fn u64(&mut self, value: u64) {
        self.bytes.extend_from_slice(&value.to_le_bytes());
    }

    fn f64(&mut self, value: f64) {
        self.bytes.extend_from_slice(&value.to_le_bytes());
    }

    fn bytes(&mut self, value: &[u8]) {
        self.u64(value.len() as u64);
        self.bytes.extend_from_slice(value);
    }

    fn string(&mut self, value: &Utf16String) {
        let units = value.to_utf16();
        self.u64(units.len() as u64);
        for unit in units.iter() {
            self.bytes.extend_from_slice(&unit.to_le_bytes());
        }
    }

    fn key(&mut self, key: &Key) {
        self.u8(match key.r#type() {
            KeyType::Invalid => 0,
            KeyType::Number => 1,
            KeyType::Date => 2,
            KeyType::String => 3,
            KeyType::Binary => 4,
            KeyType::Array => 5,
        });
        match key.value() {
            KeyValue::Double(value) => self.f64(*value),
            KeyValue::String(value) => self.string(value),
            KeyValue::Bytes(value) => self.bytes(value),
            KeyValue::Keys(keys) => {
                self.u64(keys.len() as u64);
                for key in keys {
                    self.key(key);
                }
            }
        }
    }

    fn key_path(&mut self, key_path: Option<&KeyPath>) {
        match key_path {
            None => self.u8(0),
            Some(KeyPath::String(path)) => {
                self.u8(1);
                self.string(path);
            }
            Some(KeyPath::Sequence(paths)) => {
                self.u8(2);
                self.u64(paths.len() as u64);
                for path in paths {
                    self.string(path);
                }
            }
        }
    }
}

struct Reader<'a> {
    bytes: &'a [u8],
    position: usize,
}

impl Reader<'_> {
    fn take(&mut self, length: usize) -> Option<&[u8]> {
        let end = self.position.checked_add(length)?;
        let slice = self.bytes.get(self.position..end)?;
        self.position = end;
        Some(slice)
    }

    fn u8(&mut self) -> Option<u8> {
        Some(self.take(1)?[0])
    }

    fn u64(&mut self) -> Option<u64> {
        Some(u64::from_le_bytes(self.take(8)?.try_into().ok()?))
    }

    fn count(&mut self) -> Option<usize> {
        // NB: A count can not exceed what is left to read, which keeps a damaged entry from allocating without bound.
        let count = usize::try_from(self.u64()?).ok()?;
        (count <= self.bytes.len() - self.position).then_some(count)
    }

    fn f64(&mut self) -> Option<f64> {
        Some(f64::from_le_bytes(self.take(8)?.try_into().ok()?))
    }

    fn bytes(&mut self) -> Option<Vec<u8>> {
        let length = self.count()?;
        Some(self.take(length)?.to_vec())
    }

    fn string(&mut self) -> Option<Utf16String> {
        let length = self.count()?;
        let bytes = self.take(length.checked_mul(2)?)?;
        let units: Vec<u16> = bytes.chunks_exact(2).map(|unit| u16::from_le_bytes([unit[0], unit[1]])).collect();
        Some(Utf16String::from_utf16(&units))
    }

    fn key(&mut self, depth: usize) -> Option<Rc<Key>> {
        if depth > MAXIMUM_KEY_DEPTH {
            return None;
        }
        let key_type = match self.u8()? {
            1 => KeyType::Number,
            2 => KeyType::Date,
            3 => KeyType::String,
            4 => KeyType::Binary,
            5 => KeyType::Array,
            _ => return None,
        };
        let value = match key_type {
            KeyType::Number | KeyType::Date => KeyValue::Double(self.f64()?),
            KeyType::String => KeyValue::String(self.string()?),
            KeyType::Binary => KeyValue::Bytes(self.bytes()?),
            KeyType::Array => {
                let count = self.count()?;
                let mut keys = Vec::with_capacity(count);
                for _ in 0..count {
                    keys.push(self.key(depth + 1)?);
                }
                KeyValue::Keys(keys)
            }
            KeyType::Invalid => return None,
        };
        Some(Key::create(key_type, value))
    }

    fn key_path(&mut self) -> Option<Option<KeyPath>> {
        Some(match self.u8()? {
            0 => None,
            1 => Some(KeyPath::String(self.string()?)),
            2 => {
                let count = self.count()?;
                let mut paths = Vec::with_capacity(count);
                for _ in 0..count {
                    paths.push(self.string()?);
                }
                Some(KeyPath::Sequence(paths))
            }
            _ => return None,
        })
    }
}

fn write_database(vm: &Vm, writer: &mut Writer, database: DatabaseRef) {
    writer.bytes.extend_from_slice(FORMAT);
    writer.u64(database.version());
    let object_stores = database.object_stores(vm);
    let live_object_stores: Vec<_> = object_stores.values().iter().filter(|store| !store.is_deleted()).copied().collect();
    writer.u64(live_object_stores.len() as u64);
    for store in live_object_stores {
        writer.string(&store.name());
        writer.key_path(store.key_path());
        if store.uses_a_key_generator() {
            writer.u8(1);
            writer.u64(store.key_generator().current_number());
        } else {
            writer.u8(0);
        }
        let records = store.records();
        writer.u64(records.len() as u64);
        for record in records.iter() {
            writer.key(&record.key);
            writer.bytes(&record.value);
        }
        drop(records);

        let indexes = store.indexes(vm);
        let live_indexes: Vec<_> = indexes.values().iter().filter(|index| !index.is_deleted()).copied().collect();
        writer.u64(live_indexes.len() as u64);
        for index in live_indexes {
            writer.string(&index.name());
            writer.key_path(Some(index.key_path()));
            writer.u8(u8::from(index.unique()));
            writer.u8(u8::from(index.multi_entry()));
            let records = index.records();
            writer.u64(records.len() as u64);
            for record in records.iter() {
                writer.key(&record.key);
                writer.key(&record.value);
            }
        }
    }
}

fn read_database(vm: &Vm, reader: &mut Reader<'_>, key: &StorageKey, name: &Utf16String) -> Option<()> {
    if reader.take(FORMAT.len())? != FORMAT {
        return None;
    }
    let version = reader.u64()?;

    // NB: The whole entry is read before the database is made, so that a damaged one leaves nothing behind.
    struct StoredIndex {
        name: Utf16String,
        key_path: KeyPath,
        unique: bool,
        multi_entry: bool,
        records: Vec<IndexRecord>,
    }
    struct StoredObjectStore {
        name: Utf16String,
        key_path: Option<KeyPath>,
        current_number: Option<u64>,
        records: Vec<ObjectStoreRecord>,
        indexes: Vec<StoredIndex>,
    }

    let store_count = reader.count()?;
    let mut stores = Vec::with_capacity(store_count);
    for _ in 0..store_count {
        let store_name = reader.string()?;
        let key_path = reader.key_path()?;
        let current_number = match reader.u8()? {
            0 => None,
            1 => Some(reader.u64()?),
            _ => return None,
        };
        let record_count = reader.count()?;
        let mut records = Vec::with_capacity(record_count);
        for _ in 0..record_count {
            let record_key = reader.key(0)?;
            let value: Rc<[u8]> = reader.bytes()?.into();
            records.push(ObjectStoreRecord { key: record_key, value });
        }
        let index_count = reader.count()?;
        let mut indexes = Vec::with_capacity(index_count);
        for _ in 0..index_count {
            let index_name = reader.string()?;
            let index_key_path = reader.key_path()??;
            let unique = reader.u8()? != 0;
            let multi_entry = reader.u8()? != 0;
            let record_count = reader.count()?;
            let mut records = Vec::with_capacity(record_count);
            for _ in 0..record_count {
                let record_key = reader.key(0)?;
                let value = reader.key(0)?;
                records.push(IndexRecord { key: record_key, value });
            }
            indexes.push(StoredIndex {
                name: index_name,
                key_path: index_key_path,
                unique,
                multi_entry,
                records,
            });
        }
        stores.push(StoredObjectStore {
            name: store_name,
            key_path,
            current_number,
            records,
            indexes,
        });
    }
    if reader.position != reader.bytes.len() {
        return None;
    }

    let database = Database::create_for_key_and_name(vm, key, name);
    database.set_version(version);
    for stored in stores {
        let store = ObjectStore::create(vm, database, stored.name, stored.current_number.is_some(), stored.key_path);
        if let Some(current_number) = stored.current_number {
            store.key_generator().set(current_number);
        }
        for record in stored.records {
            store.store_a_record(vm, record);
        }
        for stored_index in stored.indexes {
            let index = Index::create(
                vm,
                store,
                &stored_index.name,
                &stored_index.key_path,
                stored_index.unique,
                stored_index.multi_entry,
            );
            for record in &stored_index.records {
                Index::store_a_record(index, vm, record);
            }
        }
    }
    Some(())
}
