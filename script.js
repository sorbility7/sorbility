const firebaseConfig = {
  apiKey: "AIzaSyBDtnrgBDO-HzrMfZ9LpIpq10w16umHEwA",
  authDomain: "sorbility-4433c.firebaseapp.com",
  projectId: "sorbility-4433c",
  storageBucket: "sorbility-4433c.firebasestorage.app",
  messagingSenderId: "376231421029",
  appId: "1:376231421029:web:aa63a149967304f6b6528c"
}// Automatically load Firebase SDKs (App, Firestore, and Auth)
function loadScript(src) {
  return new Promise((resolve, reject) => {
    const s = document.createElement('script');
    s.src = src;
    s.onload = resolve;
    s.onerror = reject;
    document.head.appendChild(s);
  });
}

const FB_BASE = "https://www.gstatic." + "com/firebasejs/10.14.1/";

loadScript(FB_BASE + "firebase-app-compat.js")
  .then(() => loadScript(FB_BASE + "firebase-firestore-compat.js"))
  .then(() => loadScript(FB_BASE + "firebase-auth-compat.js"))
  .then(() => startApp())
  .catch(err => console.error("Failed to load Firebase:", err));

let db;
let auth;
let posts = [];
let currentCategory = 'all';
let activePostId = null;
let unsubscribeComments = null;

const SECRET_ADMIN_KEY = "sorbi7739";
const urlParams = new URLSearchParams(window.location.search);
const hasSecretLink = urlParams.get('admin') === SECRET_ADMIN_KEY;
let isAdmin = false;

function startApp() {
  firebase.initializeApp(firebaseConfig);
  db = firebase.firestore();
  auth = firebase.auth();

  // Monitor real Firebase Admin sign-in state
  auth.onAuthStateChanged((user) => {
    if (user) {
      isAdmin = true;
      document.getElementById('newPostBtn').style.display = 'inline-block';
    } else {
      isAdmin = false;
      document.getElementById('newPostBtn').style.display = 'none';
      if (hasSecretLink) {
        promptAdminLogin();
      }
    }
    renderPosts();
  });

  // Load posts in real time
  db.collection('posts').orderBy('createdAt', 'desc').onSnapshot((snapshot) => {
    posts = snapshot.docs.map(doc => ({
      id: doc.id,
      ...doc.data()
    }));
    renderPosts();
  }, (error) => {
    console.error("Database error:", error);
  });
}

function promptAdminLogin() {
  const email = prompt("Admin Email:");
  if (!email) return;
  const password = prompt("Admin Password:");
  if (!password) return;

  auth.signInWithEmailAndPassword(email.trim(), password)
    .then(() => alert("Admin mode unlocked!"))
    .catch((err) => alert("Login failed: " + err.message));
}

function renderPosts() {
  const grid = document.getElementById('postsGrid');
  const searchText = document.getElementById('searchInput').value.toLowerCase();
  grid.innerHTML = '';

  if (posts.length === 0) {
    grid.innerHTML = '<p style="color:#94a3b8;">No posts published yet.</p>';
    return;
  }

  posts.forEach(post => {
    const matchesCategory = currentCategory === 'all' || post.category === currentCategory;
    const matchesSearch =
      post.title.toLowerCase().includes(searchText) ||
      post.summary.toLowerCase().includes(searchText);

    if (matchesCategory && matchesSearch) {
      const deleteButtonHTML = isAdmin
        ? `<button class="delete-btn" onclick="deletePost('${post.id}')">Delete</button>`
        : '';

      const mediaHTML = post.image
        ? `<img class="card-thumb" src="${post.image}" alt="${post.title}">`
        : `<div class="card-banner">SORBILITY</div>`;

      const card = document.createElement('div');
      card.className = 'card';
      card.innerHTML = `
        ${mediaHTML}
        <div class="card-body">
          <div>
            <div class="card-header">
              <span class="badge ${post.category}">${post.category.toUpperCase()}</span>
              ${deleteButtonHTML}
            </div>
            <h3>${post.title}</h3>
            <p>${post.summary}</p>
          </div>
          <button class="read-btn" onclick="openPost('${post.id}')">View Guide & Comments</button>
        </div>
      `;
      grid.appendChild(card);
    }
  });
}

function setCategory(category, btn) {
  currentCategory = category;
  document.querySelectorAll('.filter-btn').forEach(b => b.classList.remove('active'));
  btn.classList.add('active');
  renderPosts();
}

function filterPosts() {
  renderPosts();
}

function openCreateModal() {
  if (!isAdmin) return;
  document.getElementById('createModal').style.display = 'flex';
}

function closeModal(modalId) {
  document.getElementById(modalId).style.display = 'none';
  if (modalId === 'postModal' && unsubscribeComments) {
    unsubscribeComments();
    unsubscribeComments = null;
    activePostId = null;
  }
}

function compressImage(file, callback) {
  const reader = new FileReader();
  reader.onload = function(event) {
    const img = new Image();
    img.onload = function() {
      const canvas = document.createElement('canvas');
      const maxWidth = 800;
      const scale = Math.min(1, maxWidth / img.width);
      canvas.width = img.width * scale;
      canvas.height = img.height * scale;

      const ctx = canvas.getContext('2d');
      ctx.drawImage(img, 0, 0, canvas.width, canvas.height);
      callback(canvas.toDataURL('image/jpeg', 0.75));
    };
    img.src = event.target.result;
  };
  reader.readAsDataURL(file);
}

function addPost(event) {
  event.preventDefault();
  if (!isAdmin || !db) return;

  const submitBtn = document.querySelector('.submit-post-btn');
  submitBtn.innerText = 'Publishing...';
  submitBtn.disabled = true;

  const fileInput = document.getElementById('postImageFile');
  const file = fileInput.files[0];

  const saveToFirestore = (imageDataUrl) => {
    db.collection('posts').add({
      category: document.getElementById('postCategory').value,
      title: document.getElementById('postTitle').value,
      image: imageDataUrl || '',
      summary: document.getElementById('postSummary').value,
      details: document.getElementById('postDetails').value,
      url: document.getElementById('postUrl').value.trim(),
      createdAt: Date.now()
    }).then(() => {
      document.getElementById('newPostForm').reset();
      closeModal('createModal');
    }).catch((err) => {
      alert("Error saving post: " + err.message);
    }).finally(() => {
      submitBtn.innerText = 'Publish Post';
      submitBtn.disabled = false;
    });
  };

  if (file) {
    compressImage(file, saveToFirestore);
  } else {
    saveToFirestore('');
  }
}

function deletePost(id) {
  if (!isAdmin || !db) return;
  if (confirm("Delete this post for all visitors?")) {
    db.collection('posts').doc(id).delete();
  }
}

function escapeHTML(str) {
  return str.replace(/[&<>'"]/g, tag => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', "'": '&#39;', '"': '&quot;'
  }[tag]));
}

function openPost(id) {
  const post = posts.find(p => p.id === id);
  if (!post || !db) return;

  activePostId = id;

  const modalImg = document.getElementById('modalImage');
  if (post.image) {
    modalImg.src = post.image;
    modalImg.style.display = 'block';
  } else {
    modalImg.style.display = 'none';
  }

  const badge = document.getElementById('modalBadge');
  badge.className = `badge ${post.category}`;
  badge.innerText = post.category.toUpperCase();

  document.getElementById('modalTitle').innerText = post.title;
  document.getElementById('modalBody').innerText = post.details;

  const linkBtn = document.getElementById('modalLink');
  if (post.url) {
    linkBtn.href = post.url;
    linkBtn.style.display = 'inline-block';
  } else {
    linkBtn.style.display = 'none';
  }

  const authorInput = document.getElementById('commentAuthor');
  authorInput.value = isAdmin ? 'Sorbility' : '';

  const commentsList = document.getElementById('commentsList');
  commentsList.innerHTML = '<p class="no-comments">Loading comments...</p>';

  if (unsubscribeComments) unsubscribeComments();

  unsubscribeComments = db.collection('posts').doc(id).collection('comments')
    .orderBy('createdAt', 'asc')
    .onSnapshot((snapshot) => {
      commentsList.innerHTML = '';
      if (snapshot.empty) {
        commentsList.innerHTML = '<p class="no-comments">No questions yet. Be the first to ask!</p>';
        return;
      }

      snapshot.forEach(doc => {
        const c = doc.data();
        const adminTag = c.isAdmin ? `<span class="admin-badge">Admin</span>` : '';
        const delBtn = isAdmin
          ? `<button class="delete-btn" onclick="deleteComment('${doc.id}')">Delete</button>`
          : '';

        const item = document.createElement('div');
        item.className = 'comment-item';
        item.innerHTML = `
          <div class="comment-top">
            <span class="comment-author">${escapeHTML(c.author)}${adminTag}</span>
            ${delBtn}
          </div>
          <p class="comment-body">${escapeHTML(c.text)}</p>
        `;
        commentsList.appendChild(item);
      });
    });

  document.getElementById('postModal').style.display = 'flex';
}

function addComment(event) {
  event.preventDefault();
  if (!activePostId || !db) return;

  const author = document.getElementById('commentAuthor').value.trim();
  const text = document.getElementById('commentText').value.trim();
  if (!author || !text) return;

  const btn = document.querySelector('.comment-submit-btn');
  btn.innerText = 'Posting...';
  btn.disabled = true;

  db.collection('posts').doc(activePostId).collection('comments').add({
    author: author,
    text: text,
    isAdmin: isAdmin,
    createdAt: Date.now()
  }).then(() => {
    document.getElementById('commentText').value = '';
    if (!isAdmin) document.getElementById('commentAuthor').value = '';
  }).catch(err => {
    alert("Error posting comment: " + err.message);
  }).finally(() => {
    btn.innerText = 'Post Comment';
    btn.disabled = false;
  });
}

function deleteComment(commentId) {
  if (!isAdmin || !activePostId || !db) return;
  db.collection('posts').doc(activePostId).collection('comments').doc(commentId).delete();
}
