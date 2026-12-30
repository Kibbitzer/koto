//! Spotify's search, from the web player's Pathfinder queries (as mixes.rs): one asks for a page of every kind, the
//! other for more songs than that page has. Their identifiers change with the web player: when one is refused the other
//! still answers.
use librespot_core::{error::ErrorKind, Error, Session};
use serde_json::{json, Value};
use std::collections::HashSet;

use super::{
    library::{track_records, valid_id},
    mixes::query,
    proto::{section, SEARCH_ALBUMS, SEARCH_ARTISTS, SEARCH_PLAYLISTS},
};

const SEARCH_ALL: &str = "dd4baf2c2759133c5422531bda654eadd8363589991778e0496abb8b9d9a40bc";
const SEARCH_TRACKS: &str = "b02683192a98dde7966b5e6655a79eeb62713eab703eda9902c932818dd52751";
/// The songs asked for; the page of every kind has 10 of each.
const TRACKS: usize = 30;

/// What Spotify finds for the text: artists, albums, playlists, songs, a section each.
pub async fn list(s: &Session, text: &str) -> Result<Vec<Vec<String>>, Error> {
    let all = page(s, "searchDesktop", SEARCH_ALL, json!({
        "searchTerm": text, "offset": 0, "limit": 10, "numberOfTopResults": 5, "includeAudiobooks": true,
        "includeArtistHasConcertsField": false, "includePreReleases": true, "includeAlbumPreReleases": false,
        "includeAuthors": false, "includeEpisodeContentRatingsV2": false, "isPrefix": null, "sectionFilters": ["GENERIC"]
    }));
    let songs = page(s, "searchTracks", SEARCH_TRACKS, json!({
        "searchTerm": text, "offset": 0, "limit": TRACKS, "numberOfTopResults": 20, "includeAudiobooks": true,
        "includePreReleases": false, "includeAlbumPreReleases": false, "includeAuthors": false,
        "includeEpisodeContentRatingsV2": false
    }));
    let (all, songs) = futures_util::join!(all, songs);
    let (all, songs) = either(all, songs)?;
    let mut rows = sections(&all);
    let ids = track_ids(if songs.is_null() { &all } else { &songs });
    // Only the metadata says whether a song can be played here.
    section(&mut rows, "@songs", "", track_records(s, &ids).await?);
    Ok(rows)
}

async fn page(s: &Session, name: &str, hash: &str, variables: Value) -> Result<Value, Error> {
    let reply = query(s, json!({
        "operationName": name,
        "extensions": {"persistedQuery": {"version": 1, "sha256Hash": hash}},
        "variables": variables
    })).await?;
    found(reply)
}

/// The reply's results; a refused query answers with `errors` alone.
fn found(mut reply: Value) -> Result<Value, Error> {
    match reply["data"]["searchV2"].take() {
        v @ Value::Object(_) => Ok(v),
        _ => Err(Error::internal(format!("no search results: {}", reply["errors"][0]["message"].as_str().unwrap_or("")))),
    }
}

/// Whether Spotify would not take the query itself, as for an identifier it has changed: asking again is no use. What
/// is a moment's (no answer, a rate limit, a server's failure) is not.
fn refused(e: &Error) -> bool {
    use ErrorKind::*;
    matches!(e.kind, Internal | InvalidArgument | NotFound | FailedPrecondition | PermissionDenied | Unimplemented)
}

/// Both answers, one refused as null. Any other failure is the search's, to be asked again rather than shown as half an
/// answer; so is a refusal that leaves nothing to show.
fn either(all: Result<Value, Error>, songs: Result<Value, Error>) -> Result<(Value, Value), Error> {
    let songs = match songs {
        Err(e) if refused(&e) => {
            log::warn!("search, songs: {e}");
            Value::Null
        }
        r => r?,
    };
    match all {
        Err(e) if refused(&e) && !track_ids(&songs).is_empty() => {
            log::warn!("search: {e}");
            Ok((Value::Null, songs))
        }
        r => Ok((r?, songs)),
    }
}

fn items<'a>(found: &'a Value, kind: &str) -> impl Iterator<Item = &'a Value> {
    found[kind]["items"].as_array().into_iter().flatten()
}

/// The id of a `spotify:<kind>:` address; None for anything else (a release still to come, a user).
fn id_of<'a>(v: &'a Value, kind: &str) -> Option<&'a str> {
    v["uri"].as_str()?.strip_prefix("spotify:")?.strip_prefix(kind)?.strip_prefix(':').filter(|id| valid_id(id))
}

/// Every kind but the songs. A row: id, name, artist or owner, cover.
fn sections(found: &Value) -> Vec<Vec<String>> {
    let rows = |key: &str, kind: &str, most: usize, f: fn(&Value) -> (&Value, &Value, &Value)| -> Vec<Vec<String>> {
        let mut seen = HashSet::new();
        items(found, key)
            .filter_map(|i| {
                let v = &i["data"];
                let id = id_of(v, kind)?;
                let (name, sub, pictures) = f(v);
                let name = name.as_str().filter(|n| !n.is_empty())?;
                seen.insert(id).then(|| vec![id.into(), name.into(), sub.as_str().unwrap_or("").into(), cover(pictures)])
            })
            .take(most)
            .collect()
    };
    let mut out = Vec::new();
    section(&mut out, "@artists", "artist:", rows("artists", "artist", SEARCH_ARTISTS, |v| {
        (&v["profile"]["name"], &Value::Null, &v["visuals"]["avatarImage"]["sources"])
    }));
    section(&mut out, "@albums", "album:", rows("albumsV2", "album", SEARCH_ALBUMS, |v| {
        (&v["name"], &v["artists"]["items"][0]["profile"]["name"], &v["coverArt"]["sources"])
    }));
    section(&mut out, "@playlists", "playlist:", rows("playlists", "playlist", SEARCH_PLAYLISTS, |v| {
        (&v["name"], &v["ownerV2"]["data"]["name"], &v["images"]["items"][0]["sources"])
    }));
    out
}

fn track_ids(found: &Value) -> Vec<String> {
    let mut seen = HashSet::new();
    items(found, "tracksV2")
        .filter_map(|i| id_of(&i["item"]["data"], "track").or_else(|| id_of(&i["data"], "track")))
        .filter(|id| seen.insert(*id))
        .map(str::to_owned)
        .collect()
}

/// The 40-hex image id of the picture nearest 300 px, from its address. A playlist's four covers in one have the four
/// ids one after another: the first is taken, as in the playlists' list. "" for a picture that has none.
fn cover(sources: &Value) -> String {
    let nearest = sources.as_array().into_iter().flatten().min_by_key(|p| (p["width"].as_i64().unwrap_or(300) - 300).abs());
    let name = nearest.and_then(|p| p["url"].as_str()?.rsplit('/').next()).unwrap_or("");
    if name.is_empty() || name.len() % 40 != 0 || !name.bytes().all(|b| b.is_ascii_hexdigit()) {
        return String::new();
    }
    name[..40].to_ascii_lowercase()
}

#[cfg(test)]
mod tests {
    use super::*;

    const IMG: &str = "ab67616d00001e02aaaaaaaaaaaaaaaaaaaaaaaa";

    fn answer() -> Value {
        let pics = json!([{"url": "https://i.scdn.co/image/ab67616d0000b273aaaaaaaaaaaaaaaaaaaaaaaa", "width": 640},
                          {"url": format!("https://i.scdn.co/image/{IMG}"), "width": 300}]);
        let album = |id: &str| json!({"__typename": "AlbumResponseWrapper", "data": {"uri": format!("spotify:album:{id}"), "name": "Al",
            "artists": {"items": [{"profile": {"name": "Ann"}}, {"profile": {"name": "Bob"}}]}, "coverArt": {"sources": pics}}});
        json!({"data": {"searchV2": {
            "artists": {"items": [
                {"data": {"uri": "spotify:artist:0000000000000000000r01", "profile": {"name": "Ann"}, "visuals": {"avatarImage": null}}},
                {"data": {"__typename": "NotFound"}}]},
            "albumsV2": {"items": [
                {"__typename": "PreReleaseResponseWrapper", "data": {"uri": "spotify:prerelease:0000000000000000000a09", "name": "Soon"}},
                album("0000000000000000000a01"), album("0000000000000000000a01"), album("bad")]},
            "playlists": {"items": [
                {"data": {"uri": "spotify:playlist:0000000000000000000p01", "name": "Road", "ownerV2": {"data": {"name": "Cy"}},
                          "images": {"items": [{"sources": [{"url": format!("https://mosaic.scdn.co/300/{}", IMG.repeat(4)), "width": null}]}]}}},
                {"data": {"uri": "spotify:playlist:0000000000000000000p02", "name": "Mix", "ownerV2": {"data": {"name": "Spotify"}},
                          "images": {"items": [{"sources": [{"url": "https://seeded.example/v1/x/en"}]}]}}}]},
            "tracksV2": {"items": [
                {"item": {"data": {"uri": "spotify:track:0000000000000000000t01"}}},
                {"item": {"data": {"uri": "spotify:track:0000000000000000000t01"}}},
                {"data": {"uri": "spotify:track:0000000000000000000t02"}},
                {"item": {"data": {"uri": "spotify:episode:0000000000000000000t03"}}}]}
        }}})
    }

    #[test]
    fn a_section_of_each_kind() {
        let v = found(answer()).unwrap();
        assert_eq!(sections(&v), [
            vec!["@artists", ""],
            vec!["artist:0000000000000000000r01", "Ann", "", ""],
            vec!["@albums", ""],
            vec!["album:0000000000000000000a01", "Al", "Ann", IMG],
            vec!["@playlists", ""],
            vec!["playlist:0000000000000000000p01", "Road", "Cy", IMG],
            vec!["playlist:0000000000000000000p02", "Mix", "Spotify", ""],
        ]);
        assert_eq!(track_ids(&v), ["0000000000000000000t01", "0000000000000000000t02"]);
        assert!(sections(&Value::Null).is_empty() && track_ids(&Value::Null).is_empty());
    }

    fn limited() -> Result<Value, Error> {
        Err(Error::resource_exhausted("another 7 seconds"))
    }

    fn offline() -> Result<Value, Error> {
        Err(Error::unavailable("no answer"))
    }

    #[test]
    fn one_refused_leaves_the_other() {
        let ok = || found(answer());
        let refused = || found(json!({"errors": [{"message": "PersistedQueryNotFound"}]}));
        assert!(refused().unwrap_err().to_string().contains("PersistedQueryNotFound"));
        assert!(either(ok(), ok()).is_ok());
        assert!(either(refused(), ok()).unwrap().0.is_null());
        assert!(either(ok(), refused()).unwrap().1.is_null());
        assert!(either(refused(), refused()).is_err());
        let nothing = || found(json!({"data": {"searchV2": {"tracksV2": {"items": []}}}}));
        assert!(either(refused(), nothing()).is_err(), "not \"No results\": the rest was never looked for");
        // A failure that may pass is the whole search's.
        for (e, kind) in [(limited as fn() -> _, ErrorKind::ResourceExhausted), (offline, ErrorKind::Unavailable)] {
            for (a, b) in [(e(), ok()), (ok(), e()), (refused(), e()), (e(), refused())] {
                assert_eq!(either(a, b).unwrap_err().kind, kind);
            }
        }
    }
}
